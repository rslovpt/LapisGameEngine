#pragma once
// Forward scene renderer:
//   shadow pass -> HDR MSAA lit pass -> sky -> debug lines -> resolve -> tone map
//
// Usage per frame:
//   renderer.BeginFrame(cameraView, environment);
//   renderer.SetDirectionalLight(sun);  renderer.AddPointLight(...);
//   renderer.Submit(mesh, material, transform);  ...
//   renderer.EndFrame(window.GetBackbufferFBO());

#include <vector>

#include "Lapis/Core/Base.h"
#include "Lapis/RHI/RHI.h"
#include "Lapis/Math/Geometry.h"
#include "Lapis/Renderer/Camera.h"
#include "Lapis/Renderer/GraphicsSettings.h"
#include "Lapis/Renderer/Material.h"
#include "Lapis/Renderer/Mesh.h"
#include "Lapis/Renderer/ShaderTypes.h"
#include "Lapis/Renderer/Texture.h"

namespace Lapis {

struct DirectionalLight {
    Vec3  Direction{-0.45f, -1.0f, -0.35f}; // direction the light travels
    Vec3  Color{1.0f, 0.95f, 0.88f};
    float Intensity = 3.2f;
    bool  CastShadows = true;
};

struct PointLight {
    Vec3  Position;
    Vec3  Color{1.0f};
    float Intensity = 10.0f;
    float Range = 10.0f;
};

struct Environment {
    Vec3  SkyZenith{0.045f, 0.14f, 0.48f};   // linear HDR colors
    Vec3  SkyHorizon{0.52f, 0.64f, 0.82f};
    Vec3  SkyGround{0.20f, 0.19f, 0.17f};
    float AmbientIntensity = 0.5f;
    float ReflectionIntensity = 1.0f;
    float FogDensity = 0.006f;
    float Exposure = 1.0f;
};

struct ShadowSettings {
    bool  Enabled = true;
    u32   MapSize = 2048;
    float Distance = 45.0f; // world units covered in front of the camera
};

struct RenderStats {
    u32 DrawCalls = 0;
    u32 Triangles = 0;
    u32 Instances = 0;      // objects drawn in the main pass
    u32 Submitted = 0;
    u32 Culled = 0;
    u32 PointLights = 0;
};

// Forward renderer with HDR, shadows, instancing and a full post chain.
// Talks only to the RHI, so it runs on every graphics backend.
class Renderer : NonCopyable {
public:
    bool Init(RHI::Device& device, u32 width, u32 height, u32 msaaSamples = 4);
    void Shutdown();
    void Resize(u32 width, u32 height);
    // Where the finished image goes in the window, in pixels (origin top-left).
    // Internal targets follow the rectangle's size. Default: the whole window.
    void SetOutputRect(i32 x, i32 y, u32 width, u32 height);
    u32  GetOutputWidth() const { return m_Width; }
    u32  GetOutputHeight() const { return m_Height; }
    void SetMSAA(u32 samples);          // recreates the HDR target
    u32  GetMSAA() const { return m_Samples; }

    // Applies every quality / effect / post-processing option. Options the
    // GPU or backend can't run fall back automatically (see GraphicsSettings).
    void ApplySettings(const GraphicsSettings& requested);
    const GraphicsSettings& GetSettings() const { return m_Settings; }
    const GPUInfo& GetGPUInfo() const { return m_GPU; }
    GraphicsAPI GetAPI() const;
    u32 GetRenderWidth() const { return m_RenderWidth; }    // internal resolution
    u32 GetRenderHeight() const { return m_RenderHeight; }

    void BeginFrame(const CameraView& camera, const Environment& env = {});
    void SetDirectionalLight(const DirectionalLight& light) { m_Sun = light; }
    void AddPointLight(const PointLight& light);
    // Draws `mesh` with `material`. With no material, a model's own
    // materials are used (one per part); meshes without any get the default.
    void Submit(const Ref<Mesh>& mesh, const Ref<Material>& material, const Mat4& transform, const Vec4& tint = Vec4(1.0f));
    void EndFrame();                    // renders everything into the window

    void DrawLine(const Vec3& a, const Vec3& b, const Vec4& color = {1, 1, 0, 1});
    void DrawAABB(const AABB& box, const Vec4& color = {0, 1, 0, 1});
    void DrawWireSphere(const Vec3& center, float radius, const Vec4& color = {0, 1, 1, 1});
    void DrawAxes(const Mat4& transform, float size = 1.0f);

    ShadowSettings& GetShadowSettings() { return m_ShadowSettings; }
    const RenderStats& GetStats() const { return m_Stats; }
    const Ref<Texture2D>& GetWhiteTexture() const { return m_White; }


private:
    struct DrawItem {
        Mesh*     MeshPtr;
        Material* MaterialPtr;
        Mat4      Transform;
        Vec4      Tint;
        AABB      WorldBounds;
        u32       FirstIndex, IndexCount;   // the part of the mesh (SubMesh)
        float     Depth;                    // translucent: distance to the camera (back to front)
    };
    struct DebugVertex { Vec3 Position; Vec4 Color; };
    // Per-instance data uploaded every frame: the model matrix as three rows
    // (the last row of an affine transform is always 0,0,0,1) plus a packed
    // RGBA8 tint. 52 bytes instead of 80 (Mat4 + Vec4).
    struct InstanceData {
        Vec4 Row0, Row1, Row2;
        u32  Tint;
    };
    static_assert(sizeof(InstanceData) == 52, "InstanceData must stay packed");
    struct Batch { Mesh* MeshPtr; Material* MaterialPtr; size_t First; u32 Count; u32 FirstIndex, IndexCount; };

    // A render target and its textures; everything is released automatically
    // (RAII). Members are destroyed in reverse order: RT first, then textures.
    struct Target {
        RHI::OwnedTexture Color, Depth;
        RHI::OwnedRenderTarget RT;
        u32 Width = 0, Height = 0;
    };
    void CreateTarget(Target& t, u32 w, u32 h, RHI::Format color, RHI::Format depth, u32 samples, const char* name);
    void DestroyTarget(Target& t);

    struct ShadowCascades {
        Mat4  LightSpace[4] = {Mat4::Identity(), Mat4::Identity(), Mat4::Identity(), Mat4::Identity()};
        float Splits[4] = {}, Texel[4] = {}, Bias[4] = {};
        int   Count = 0;
    };
    void ShadowPass(ShadowCascades& out);
    void MainPass(const ShadowCascades& shadow, bool shadows);
    Vec3 SunTint() const;
    void SkyPass();
    void LinePass();
    void PostPass();
    void SSAOPass();
    void BloomPass();
    void ExposurePass();
    void CreatePostTargets();
    void CreatePipelines();
    void DestroyPipelines();
    void FullscreenPass(RHI::PipelineHandle pipeline);
    RHI::BufferView BuildBatches(const std::vector<const DrawItem*>& items, std::vector<Batch>& out);
    void BindMaterial(const Material& m);
    void TranslucentPass(const ShaderTypes::LitPass& pass, const Frustum& frustum);
    void AddItem(Mesh* mesh, Material* material, const Mat4& transform, const Vec4& tint, const AABB& bounds, u32 first, u32 count);

    RHI::Device* m_Device = nullptr;
    u32 m_Width = 0, m_Height = 0;               // output size
    i32 m_OutX = 0, m_OutY = 0;                  // output position in the window (pixels)
    void BeginOutputPass(RHI::RenderTargetHandle rt);   // rt = {} -> window, limited to the output rect
    u32 m_RenderWidth = 0, m_RenderHeight = 0;   // internal size (render scale)
    u32 m_Samples = 4;

    struct Pipelines {
        RHI::OwnedPipeline Lit, LitTwoSided, Translucent, TranslucentTwoSided, Shadow, ShadowMasked;
        RHI::OwnedPipeline Sky, Line, SSAO, Blur, BloomDown, BloomUp, Composite, FXAA, Upscale, Sharpen;
        RHI::OwnedPipeline LumDown, LumAverage, LumAdapt;
    } m_P;
    u32 m_PipelineSamples = 0;                   // MSAA the scene pipelines were built for

    Target m_HDR;            // multisampled scene (or single-sampled if MSAA off)
    Target m_Resolve;        // single-sampled HDR color + depth
    Target m_ShadowMap;
    Target m_AO, m_AOBlur;   // half internal resolution
    Target m_LDR[2];         // internal resolution
    Target m_Out;            // output resolution (upscale -> sharpen)
    Target m_Lum, m_LumSmall;     // auto exposure: 64x64 log2 luminance, 8x8 averages
    Target m_Adapted[2];          // 1x1 adapted log2 luminance (ping-pong: last frame / this frame)
    u32    m_AdaptIndex = 0;
    bool   m_AdaptValid = false;  // false: the next frame adapts instantly (first frame, settings change)
    double m_LastFrameTime = 0.0; // seconds (steady clock), for the adaptation speed
    std::vector<Target> m_BloomMips;
    u32 m_ShadowMapSize = 0;

    std::vector<InstanceData> m_InstanceData;
    // Per-frame scratch (cleared, never shrunk: no heap allocations once warm).
    std::vector<u8>              m_Inside;
    std::vector<const DrawItem*> m_Visible, m_Casters;
    std::vector<Batch>           m_Batches;
    Ref<Texture2D> m_White, m_Black, m_FlatNormal;
    GraphicsSettings m_Settings;
    GPUInfo m_GPU;
    Mat4  m_PrevViewProj = Mat4::Identity();
    bool  m_HasPrevFrame = false;
    float m_Time = 0.0f;

    CameraView        m_Camera;
    Environment       m_Env;
    DirectionalLight  m_Sun;
    ShadowSettings    m_ShadowSettings;
    std::vector<PointLight> m_PointLights;
    std::vector<DrawItem>   m_DrawList;      // opaque + masked
    std::vector<DrawItem>   m_Translucent;   // alpha blended (drawn after the sky, back to front)
    std::vector<DebugVertex> m_Lines;
    RenderStats m_Stats;
    bool m_Initialized = false;
};

} // namespace Lapis
