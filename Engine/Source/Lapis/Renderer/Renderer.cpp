#include "Lapis/Renderer/Renderer.h"

#include <chrono>

#include <algorithm>
#include <cmath>

#include "Lapis/Core/JobSystem.h"
#include "Lapis/Core/Log.h"
#include "Lapis/Renderer/ShaderTypes.h"

namespace Lapis {

// GPU memory: packed 32-bit HDR color (half of RGBA16F; alpha is never read)
// and 16-bit shadow depth (half of D32F; each cascade's depth range is small).
constexpr RHI::Format HDRFormat = RHI::Format::RG11B10F;
constexpr RHI::Format ShadowFormat = RHI::Format::D16;

namespace {
constexpr u32 MaxPointLights = (u32)ShaderTypes::MaxPointLights;

// Vertex layouts.
std::vector<RHI::VertexAttribute> MeshLayout(bool instanced, bool full) {
    using RHI::AttribFormat;
    std::vector<RHI::VertexAttribute> a = {{0, 0, AttribFormat::Float3, 0}};
    if (full) {
        a.push_back({1, 0, AttribFormat::Float3, 12});
        a.push_back({2, 0, AttribFormat::Float2, 24});
        a.push_back({8, 0, AttribFormat::UNorm8x4, 32});   // packed vertex color
    }
    if (instanced) {
        for (u8 i = 0; i < 3; ++i) a.push_back({u8(3 + i), 1, AttribFormat::Float4, u32(i * 16)});   // model rows
        if (full) a.push_back({7, 1, AttribFormat::UNorm8x4, 48});                                      // packed tint
    }
    return a;
}
} // namespace

GraphicsAPI Renderer::GetAPI() const {
    if (m_Device && m_Device->GetInfo().Api == RHI::API::D3D12) return GraphicsAPI::DirectX12;
    if (m_Device && m_Device->GetInfo().Api == RHI::API::Vulkan) return GraphicsAPI::Vulkan;
    return GraphicsAPI::OpenGL;
}

// =============================================================================
// Setup
// =============================================================================
void Renderer::CreateTarget(Target& t, u32 w, u32 h, RHI::Format color, RHI::Format depth, u32 samples, const char* name) {
    w = std::max(w, 1u);
    h = std::max(h, 1u);
    if (t.RT && t.Width == w && t.Height == h) {
        const RHI::TextureDesc* d = t.Color ? m_Device->GetTextureDesc(t.Color) : m_Device->GetTextureDesc(t.Depth);
        if (d && d->Samples == samples) return;   // unchanged
    }
    DestroyTarget(t);
    RHI::TextureDesc desc;
    desc.Width = w;
    desc.Height = h;
    desc.Samples = samples;
    desc.RenderTarget = true;
    desc.Name = name;
    if (color != RHI::Format::None) { desc.Fmt = color; t.Color = RHI::OwnedTexture(*m_Device, m_Device->CreateTexture(desc)); }
    if (depth != RHI::Format::None) { desc.Fmt = depth; t.Depth = RHI::OwnedTexture(*m_Device, m_Device->CreateTexture(desc)); }
    t.RT = RHI::OwnedRenderTarget(*m_Device, m_Device->CreateRenderTarget(t.Color, t.Depth, name));
    t.Width = w;
    t.Height = h;
}

void Renderer::DestroyTarget(Target& t) {
    t.RT.Reset();      // the render target first, then its textures
    t = Target{};
}

bool Renderer::Init(RHI::Device& device, u32 width, u32 height, u32 msaaSamples) {
    m_Device = &device;
    m_Width = width ? width : 1;
    m_Height = height ? height : 1;
    const RHI::DeviceInfo& info = device.GetInfo();
    m_Samples = std::max(1u, std::min(msaaSamples, info.MaxSamples));
    m_GPU = GPUInfo::FromDevice(info);
    LAPIS_INFO("GPU: {} ({}), {}", m_GPU.Name, GPUInfo::VendorString(m_GPU.Vendor), m_GPU.APIVersion);

    m_White = Texture2D::CreateSolid({1, 1, 1, 1});
    m_Black = Texture2D::CreateSolid({0, 0, 0, 1});
    {
        Image flat;   // (0.5, 0.5, 1): a tangent-space normal pointing straight out
        flat.Width = flat.Height = 1;
        flat.Pixels = {128, 128, 255, 255};
        TextureSpec spec;
        spec.SRGB = false;
        spec.Mipmaps = false;
        spec.Filter = TextureFilter::Nearest;
        m_FlatNormal = CreateRef<Texture2D>(flat, spec);
    }
    m_ShadowMapSize = m_ShadowSettings.MapSize;
    CreateTarget(m_ShadowMap, m_ShadowMapSize, m_ShadowMapSize, RHI::Format::None, ShadowFormat, 1, "ShadowMap");
    CreatePostTargets();
    CreatePipelines();
    if (!m_P.Lit || !m_P.LitTwoSided || !m_P.Translucent || !m_P.Shadow || !m_P.ShadowMasked || !m_P.Sky || !m_P.Composite || !m_P.Line) {
        LAPIS_FATAL("Renderer: built-in shaders failed to compile on {}", RHI::APIName(info.Api));
        return false;
    }
    m_Initialized = true;
    LAPIS_INFO("Renderer initialized ({}x{}, {}x MSAA, shadow map {}, {})", m_Width, m_Height, m_Samples, m_ShadowMapSize,
               RHI::APIName(info.Api));
    return true;
}

void Renderer::CreatePipelines() {
    DestroyPipelines();
    using namespace RHI;
    using RF = RHI::Format;
    auto make = [&](const char* shader, RF color, RF depth, u32 samples, auto&& configure) {
        PipelineDesc d;
        d.Shader = shader;
        d.ColorFormat = color;
        d.DepthFormat = depth;
        d.Samples = samples;
        d.Name = shader;
        configure(d);
        return RHI::OwnedPipeline(*m_Device, m_Device->CreatePipeline(d));
    };
    auto none = [](PipelineDesc&) {};

    // Scene pipelines (HDR target, MSAA).
    // Lit variants: opaque / masked (one-sided, two-sided) and translucent
    // (alpha blended, depth test without writes).
    auto lit = [&](CullMode cull, bool translucent) {
        return make("Lit", HDRFormat, RF::D24, m_Samples, [&](PipelineDesc& d) {
            d.Attributes = MeshLayout(true, true);
            d.Strides[0] = sizeof(Vertex);
            d.Strides[1] = sizeof(InstanceData);
            d.Cull = cull;
            d.Depth = translucent ? DepthMode::LessEqualRead : DepthMode::Less;
            d.Blend = translucent ? BlendMode::Alpha : BlendMode::Opaque;
        });
    };
    m_P.Lit = lit(CullMode::Back, false);
    m_P.LitTwoSided = lit(CullMode::None, false);
    m_P.Translucent = lit(CullMode::Back, true);
    m_P.TranslucentTwoSided = lit(CullMode::None, true);
    m_P.Sky = make("Sky", HDRFormat, RF::D24, m_Samples, [](PipelineDesc& d) { d.Depth = DepthMode::LessEqualRead; });
    m_P.Line = make("Line", HDRFormat, RF::D24, m_Samples, [](PipelineDesc& d) {
        d.Attributes = {{0, 0, AttribFormat::Float3, 0}, {1, 0, AttribFormat::Float4, 12}};
        d.Strides[0] = sizeof(DebugVertex);
        d.Prim = Topology::Lines;
        d.Depth = DepthMode::Less;
    });
    m_P.Shadow = make("Shadow", RF::None, ShadowFormat, 1, [](PipelineDesc& d) {
        d.Attributes = MeshLayout(true, false);
        d.Strides[0] = sizeof(Vertex);
        d.Strides[1] = sizeof(InstanceData);
        d.Cull = CullMode::None;          // single-sided geometry (planes) must still cast
        d.Depth = DepthMode::Less;
        d.DepthBias = 4.0f;
        d.SlopeBias = 2.0f;
    });
    m_P.ShadowMasked = make("ShadowMasked", RF::None, ShadowFormat, 1, [](PipelineDesc& d) {
        d.Attributes = MeshLayout(true, true);
        d.Strides[0] = sizeof(Vertex);
        d.Strides[1] = sizeof(InstanceData);
        d.Cull = CullMode::None;
        d.Depth = DepthMode::Less;
        d.DepthBias = 4.0f;
        d.SlopeBias = 2.0f;
    });
    // Post (single-sampled).
    m_P.SSAO = make("SSAO", RF::RGBA8, RF::None, 1, none);
    m_P.Blur = make("Blur", RF::RGBA8, RF::None, 1, none);
    m_P.BloomDown = make("BloomDown", HDRFormat, RF::None, 1, none);
    m_P.BloomUp = make("BloomUp", HDRFormat, RF::None, 1, [](PipelineDesc& d) { d.Blend = BlendMode::Additive; });
    m_P.Composite = make("Composite", RF::RGBA8, RF::None, 1, none);
    m_P.FXAA = make("FXAA", RF::RGBA8, RF::None, 1, none);
    m_P.LumDown = make("LumDown", RF::R32F, RF::None, 1, none);
    m_P.LumAverage = make("LumAverage", RF::R32F, RF::None, 1, none);
    m_P.LumAdapt = make("LumAdapt", RF::R32F, RF::None, 1, none);
    m_P.Upscale = make("Upscale", RF::RGBA8, RF::None, 1, none);
    m_P.Sharpen = make("Sharpen", RF::RGBA8, RF::None, 1, none);
    m_PipelineSamples = m_Samples;
}

void Renderer::DestroyPipelines() { m_P = Pipelines{}; }   // each OwnedPipeline releases itself

void Renderer::Shutdown() {
    if (!m_Device) return;
    DestroyPipelines();
    DestroyTarget(m_HDR); DestroyTarget(m_Resolve); DestroyTarget(m_ShadowMap);
    DestroyTarget(m_AO); DestroyTarget(m_AOBlur); DestroyTarget(m_LDR[0]); DestroyTarget(m_LDR[1]); DestroyTarget(m_Out);
    DestroyTarget(m_Lum); DestroyTarget(m_LumSmall); DestroyTarget(m_Adapted[0]); DestroyTarget(m_Adapted[1]);
    m_AdaptValid = false;
    for (Target& t : m_BloomMips) DestroyTarget(t);
    m_BloomMips.clear();
    m_White.reset(); m_Black.reset(); m_FlatNormal.reset();
    // Release memory (not just size): the renderer may be re-initialized on another device.
    m_PointLights = {}; m_Lines = {}; m_InstanceData = {}; m_DrawList = {}; m_Translucent = {};
    m_Inside = {}; m_Visible = {}; m_Casters = {}; m_Batches = {};
    m_Initialized = false;
    m_Device = nullptr;
}

void Renderer::Resize(u32 width, u32 height) {
    if (!m_Initialized || width == 0 || height == 0) return;
    m_Width = width;
    m_Height = height;
    CreatePostTargets();
}

void Renderer::SetOutputRect(i32 x, i32 y, u32 width, u32 height) {
    m_OutX = x;
    m_OutY = y;
    width = std::max(width, 1u);
    height = std::max(height, 1u);
    if (width != m_Width || height != m_Height) Resize(width, height);
}

void Renderer::BeginOutputPass(RHI::RenderTargetHandle rt) {
    m_Device->BeginPass(rt);
    if (!rt && (m_OutX != 0 || m_OutY != 0)) m_Device->SetViewport(m_OutX, m_OutY, m_Width, m_Height);
    else if (!rt) m_Device->SetViewport(0, 0, m_Width, m_Height);
}

// (Re)creates every resolution-dependent target. Unchanged targets are kept.
void Renderer::CreatePostTargets() {
    using RHI::Format;
    const float scale = Clamp(m_Settings.RenderScale, 0.25f, 2.0f);
    m_RenderWidth = std::max(1u, (u32)std::lround(m_Width * scale));
    m_RenderHeight = std::max(1u, (u32)std::lround(m_Height * scale));
    const u32 rw = m_RenderWidth, rh = m_RenderHeight;
    CreateTarget(m_HDR, rw, rh, HDRFormat, Format::D24, m_Samples, "HDR");
    CreateTarget(m_Resolve, rw, rh, HDRFormat, Format::D24, 1, "Resolve");
    CreateTarget(m_AO, rw / 2, rh / 2, Format::RGBA8, Format::None, 1, "SSAO");
    CreateTarget(m_AOBlur, rw / 2, rh / 2, Format::RGBA8, Format::None, 1, "SSAOBlur");
    CreateTarget(m_LDR[0], rw, rh, Format::RGBA8, Format::None, 1, "LDR0");
    CreateTarget(m_LDR[1], rw, rh, Format::RGBA8, Format::None, 1, "LDR1");
    CreateTarget(m_Out, m_Width, m_Height, Format::RGBA8, Format::None, 1, "Output");
    CreateTarget(m_Lum, 64, 64, Format::R32F, Format::None, 1, "Luminance");
    CreateTarget(m_LumSmall, 8, 8, Format::R32F, Format::None, 1, "LuminanceAverage");
    CreateTarget(m_Adapted[0], 1, 1, Format::R32F, Format::None, 1, "AdaptedLuminance");
    CreateTarget(m_Adapted[1], 1, 1, Format::R32F, Format::None, 1, "AdaptedLuminance");

    // Bloom chain: half resolution down to ~8 px, at most 6 levels.
    u32 w = rw / 2, h = rh / 2;
    size_t level = 0;
    for (; level < 6 && w >= 8 && h >= 8; ++level, w /= 2, h /= 2) {
        if (level >= m_BloomMips.size()) m_BloomMips.emplace_back();
        CreateTarget(m_BloomMips[level], w, h, HDRFormat, Format::None, 1, "Bloom");
    }
    if (level == 0) { if (m_BloomMips.empty()) m_BloomMips.emplace_back(); CreateTarget(m_BloomMips[0], 1, 1, HDRFormat, Format::None, 1, "Bloom"); level = 1; }
    for (size_t i = level; i < m_BloomMips.size(); ++i) DestroyTarget(m_BloomMips[i]);
    m_BloomMips.resize(level);
    m_HasPrevFrame = false;
}

void Renderer::ApplySettings(const GraphicsSettings& requested) {
    GraphicsSettings s = requested;
    const std::string changes = s.ResolveForHardware(m_GPU, GetAPI());
    if (!changes.empty()) LAPIS_INFO("Graphics settings adjusted for this GPU/backend: {}", changes);
    const bool rescale = s.RenderScale != m_Settings.RenderScale;
    m_Settings = s;
    if (!m_Initialized) return;
    SetMSAA(s.MSAASamples());
    m_ShadowSettings.Enabled = s.ShadowMapSize() > 0;
    if (s.ShadowMapSize() > 0) m_ShadowSettings.MapSize = s.ShadowMapSize();
    m_ShadowSettings.Distance = s.ShadowDistance;
    m_Device->SetMaxAnisotropy(s.AnisotropyLevel());
    if (rescale) CreatePostTargets();
}

void Renderer::SetMSAA(u32 samples) {
    if (!m_Initialized) return;
    samples = std::max<u32>(1, std::min<u32>(samples, m_Device->GetInfo().MaxSamples));
    if (samples == m_Samples) return;
    m_Samples = samples;
    CreateTarget(m_HDR, m_RenderWidth, m_RenderHeight, HDRFormat, RHI::Format::D24, m_Samples, "HDR");
    CreatePipelines();   // scene pipelines are created for a sample count
    m_HasPrevFrame = false;
}

// =============================================================================
// Frame
// =============================================================================
void Renderer::BeginFrame(const CameraView& camera, const Environment& env) {
    m_Camera = camera;
    m_Env = env;
    m_DrawList.clear();
    m_Translucent.clear();
    m_PointLights.clear();
    m_Lines.clear();
    m_Stats = {};
    if (m_Initialized && m_ShadowSettings.MapSize != m_ShadowMapSize) {
        m_ShadowMapSize = m_ShadowSettings.MapSize;
        CreateTarget(m_ShadowMap, m_ShadowMapSize, m_ShadowMapSize, RHI::Format::None, ShadowFormat, 1, "ShadowMap");
    }
}

void Renderer::AddPointLight(const PointLight& light) {
    if (m_PointLights.size() < 1024) m_PointLights.push_back(light);
}

void Renderer::AddItem(Mesh* mesh, Material* material, const Mat4& transform, const Vec4& tint, const AABB& bounds, u32 first, u32 count) {
    if (count == 0) return;
    if (material && material->IsTranslucent())
        m_Translucent.push_back({mesh, material, transform, tint, bounds, first, count, 0.0f});
    else
        m_DrawList.push_back({mesh, material, transform, tint, bounds, first, count, 0.0f});
}

void Renderer::Submit(const Ref<Mesh>& mesh, const Ref<Material>& material, const Mat4& transform, const Vec4& tint) {
    if (!mesh) return;
    ++m_Stats.Submitted;
    const AABB bounds = mesh->GetBounds().Transformed(transform);
    if (material || !mesh->HasMaterials()) {   // one material for the whole mesh: a single draw
        AddItem(mesh.get(), material.get(), transform, tint, bounds, 0, mesh->GetIndexCount());
        return;
    }
    const auto& materials = mesh->GetMaterials();
    for (const SubMesh& part : mesh->GetSubMeshes()) {
        Material* m = part.MaterialSlot < materials.size() ? materials[part.MaterialSlot].get() : nullptr;
        AddItem(mesh.get(), m, transform, tint, bounds, part.FirstIndex, part.IndexCount);
    }
}

void Renderer::EndFrame() {
    if (!m_Initialized) return;
    const u32 drawsBefore = m_Device->FrameDrawCalls;

    // Group by pipeline (one- / two-sided), material, mesh and part:
    // identical neighbours become instanced batches.
    std::sort(m_DrawList.begin(), m_DrawList.end(), [](const DrawItem& a, const DrawItem& b) {
        const bool ta = a.MaterialPtr && a.MaterialPtr->DoubleSided, tb = b.MaterialPtr && b.MaterialPtr->DoubleSided;
        if (ta != tb) return tb;
        if (a.MaterialPtr != b.MaterialPtr) return a.MaterialPtr < b.MaterialPtr;
        if (a.MeshPtr != b.MeshPtr) return a.MeshPtr < b.MeshPtr;
        return a.FirstIndex < b.FirstIndex;
    });

    // Keep the point lights closest to the camera (relative to their range).
    const size_t maxLights = (size_t)Clamp(m_Settings.MaxPointLights, 0, (int)MaxPointLights);
    if (m_PointLights.size() > maxLights) {
        const Vec3 eye = m_Camera.Position;
        std::partial_sort(m_PointLights.begin(), m_PointLights.begin() + maxLights, m_PointLights.end(), [&](const PointLight& a, const PointLight& b) {
            return Distance(a.Position, eye) - a.Range < Distance(b.Position, eye) - b.Range;
        });
        m_PointLights.resize(maxLights);
    }

    // Settings that act through the environment.
    m_Env.FogDensity *= m_Settings.Fog ? m_Settings.FogAmount : 0.0f;
    m_Env.ReflectionIntensity *= m_Settings.Reflections;

    ShadowCascades cascades;
    const bool shadows = m_Sun.CastShadows && m_ShadowSettings.Enabled && m_ShadowMapSize > 0;
    if (shadows) ShadowPass(cascades);
    MainPass(cascades, shadows);
    PostPass();
    m_Stats.PointLights = (u32)m_PointLights.size();
    m_Stats.DrawCalls = m_Device->FrameDrawCalls - drawsBefore;
}

RHI::BufferView Renderer::BuildBatches(const std::vector<const DrawItem*>& items, std::vector<Batch>& out) {
    out.clear();
    m_InstanceData.clear();
    m_InstanceData.reserve(items.size());
    for (const DrawItem* item : items) {
        if (!out.empty() && out.back().MeshPtr == item->MeshPtr && out.back().MaterialPtr == item->MaterialPtr &&
            out.back().FirstIndex == item->FirstIndex && out.back().IndexCount == item->IndexCount)
            ++out.back().Count;
        else
            out.push_back({item->MeshPtr, item->MaterialPtr, m_InstanceData.size(), 1, item->FirstIndex, item->IndexCount});
        const Mat4& m = item->Transform;   // column-major: (row r, col c) = m[c * 4 + r]
        m_InstanceData.push_back({Vec4(m(0, 0), m(0, 1), m(0, 2), m(0, 3)),
                                  Vec4(m(1, 0), m(1, 1), m(1, 2), m(1, 3)),
                                  Vec4(m(2, 0), m(2, 1), m(2, 2), m(2, 3)),
                                  PackColor(item->Tint)});
    }
    if (m_InstanceData.empty()) return {};
    return m_Device->Transient(m_InstanceData.data(), m_InstanceData.size() * sizeof(InstanceData), sizeof(InstanceData));
}

// Cascaded shadow maps: the view range [0, ShadowDistance] is split into
// (up to) 4 slices, each rendered into one quarter of the shadow atlas with
// its own light projection (bounding sphere fit + texel snapping = stable).
void Renderer::ShadowPass(ShadowCascades& out) {
    const float maxDist = std::max(m_ShadowSettings.Distance, 1.0f);
    const int count = m_ShadowMapSize >= 2048 ? 4 : 2;
    const u32 res = std::max(m_ShadowMapSize / 2, 1u);
    out.Count = count;

    // Practical split scheme (log/uniform blend).
    const float nearZ = 0.1f, lambda = 0.8f;
    float splits[ShaderTypes::MaxCascades] = {};
    for (int i = 0; i < count; ++i) {
        const float t = (float)(i + 1) / (float)count;
        const float logS = nearZ * std::pow(maxDist / nearZ, t);
        const float uniS = nearZ + (maxDist - nearZ) * t;
        splits[i] = lambda * logS + (1.0f - lambda) * uniS;
    }
    splits[count - 1] = maxDist;

    // Camera frustum shape from the projection matrix.
    const Mat4& P = m_Camera.Projection;
    const bool ortho = std::fabs(P(3, 3) - 1.0f) < 1e-4f;
    const float tx = 1.0f / std::max(std::fabs(P(0, 0)), 1e-6f), ty = 1.0f / std::max(std::fabs(P(1, 1)), 1e-6f);
    const float k2 = tx * tx + ty * ty;
    const Vec3 forward = m_Camera.Forward();
    const Vec3 dir = Normalize(m_Sun.Direction);
    const Vec3 up = std::fabs(dir.y) > 0.99f ? Vec3(0, 0, 1) : Vec3::Up();

    RHI::ClearValues clear;
    clear.Depth = true;
    m_Device->BeginPass(m_ShadowMap.RT, clear);
    float prev = 0.0f;
    for (int c = 0; c < count; ++c) {
        const float n = prev, f = splits[c];
        prev = f;
        // Bounding sphere of the slice (center on the view axis).
        float centerZ, radius;
        if (ortho) {
            centerZ = (n + f) * 0.5f;
            radius = std::sqrt((f - n) * (f - n) * 0.25f + k2);
        } else {
            centerZ = std::min(f, (n + f) * 0.5f * (1.0f + k2));
            radius = std::sqrt((f - centerZ) * (f - centerZ) + f * f * k2);
        }
        radius = std::ceil(radius * 16.0f) / 16.0f;   // quantized: stable texel size
        const Vec3 center = m_Camera.Position + forward * centerZ;
        const float back = radius + 150.0f;            // casters behind the slice (tall objects, terrain)
        const Mat4 view = LookAt(center - dir * back, center, up);
        Mat4 proj = Orthographic(-radius, radius, -radius, radius, 0.1f, back + radius);
        const float half = (float)res * 0.5f;
        const Vec3 origin = (proj * view).TransformPoint(Vec3(0.0f)) * half;
        proj(0, 3) += (std::round(origin.x) - origin.x) / half;
        proj(1, 3) += (std::round(origin.y) - origin.y) / half;
        const Mat4 lightSpace = proj * view;
        const float texelWorld = 2.0f * radius / (float)res;
        out.LightSpace[c] = lightSpace;
        out.Splits[c] = f;
        out.Texel[c] = texelWorld;
        out.Bias[c] = std::max(0.75f * texelWorld / (back + radius), 2.0f / 65535.0f);   // 0..1 depth units, >= 2 D16 steps

        const Frustum lightFrustum(lightSpace);
        m_Casters.clear();
        for (const DrawItem& item : m_DrawList) {   // translucent surfaces cast no shadows
            if (item.MaterialPtr && (!item.MaterialPtr->CastShadows || item.MaterialPtr->Unlit)) continue;
            if (!lightFrustum.Intersects(item.WorldBounds)) continue;
            // Tiny objects don't need far cascades.
            if (c >= 2 && Length(item.WorldBounds.Size()) < texelWorld * 2.0f) continue;
            m_Casters.push_back(&item);
        }
        if (m_Casters.empty()) continue;
        const RHI::BufferView instances = BuildBatches(m_Casters, m_Batches);
        m_Device->SetViewport((i32)((c % 2) * res), (i32)((c < 2 ? 0 : 1) * res), res, res);
        ShaderTypes::MatrixOnly cb{lightSpace};
        int masked = -1;   // pipeline state: masked materials sample the albedo alpha
        const Material* bound = nullptr;
        for (const Batch& b : m_Batches) {
            const bool cut = b.MaterialPtr && b.MaterialPtr->IsMasked();
            if ((int)cut != masked) {
                masked = (int)cut;
                m_Device->SetPipeline(cut ? m_P.ShadowMasked : m_P.Shadow);
                m_Device->SetConstants(0, &cb, sizeof(cb));
                bound = nullptr;
            }
            if (cut && b.MaterialPtr != bound) {
                bound = b.MaterialPtr;
                BindMaterial(*bound);
            }
            b.MeshPtr->Bind(*m_Device);
            m_Device->SetVertexBuffer(1, {instances.Buffer, instances.Offset + b.First * sizeof(InstanceData), sizeof(InstanceData)});
            m_Device->DrawIndexed(b.IndexCount, b.Count, b.FirstIndex);
        }
    }
    m_Device->EndPass();
}

// Sunlight passes through more atmosphere when the sun is low: warmer, dimmer.
Vec3 Renderer::SunTint() const {
    const float h = Normalize(-m_Sun.Direction).y;
    const float t = Clamp(h * 2.5f, 0.0f, 1.0f);
    const Vec3 warm(1.0f, 0.55f, 0.3f);
    const float fade = Clamp(h * 6.0f + 0.35f, 0.0f, 1.0f);   // below the horizon: fades out
    return Lerp(warm, Vec3(1.0f), t) * fade;
}

void Renderer::MainPass(const ShadowCascades& shadow, bool shadows) {
    const Mat4 viewProj = m_Camera.ViewProjection();
    const Frustum frustum(viewProj);

    // Pass constants.
    ShaderTypes::LitPass pass{};
    pass.ViewProjection = viewProj;
    for (int c = 0; c < ShaderTypes::MaxCascades; ++c) {
        pass.LightSpace[c] = shadow.LightSpace[c];
        pass.CascadeSplits[c] = shadow.Splits[c];
        pass.CascadeTexel[c] = shadow.Texel[c];
        pass.CascadeBias[c] = shadow.Bias[c];
    }
    pass.CameraPos = Vec4(m_Camera.Position, m_ShadowSettings.Distance);
    pass.CameraForward = Vec4(m_Camera.Forward(), (float)shadow.Count);
    pass.SunDirection = Vec4(Normalize(m_Sun.Direction), 0.0f);
    pass.SunColor = Vec4(m_Sun.Color * m_Sun.Intensity * SunTint(), 0.0f);
    pass.AmbientSky = Vec4(0.0f, 0.0f, 0.0f, m_Env.AmbientIntensity);
    pass.AmbientGround = Vec4(0.0f);
    pass.FogColorDensity = Vec4(m_Env.SkyHorizon, m_Env.FogDensity);
    pass.FogParams = Vec4(0.035f, 0.0f, 0.25f, 0.0f);
    pass.SkyZenith = Vec4(m_Env.SkyZenith, 0.0f);
    pass.SkyHorizon = Vec4(m_Env.SkyHorizon, 0.0f);
    pass.SkyGround = Vec4(m_Env.SkyGround, 0.0f);
    pass.Params = Vec4(m_Env.ReflectionIntensity, 1.0f / (float)std::max(m_ShadowMapSize, 1u), shadows ? 1.0f : 0.0f,
                       (float)Clamp(m_Settings.ShadowSoftness, 0, 2));
    pass.LightCount = Vec4((float)m_PointLights.size(), 0, 0, 0);
    for (size_t i = 0; i < m_PointLights.size(); ++i) {
        const PointLight& l = m_PointLights[i];
        pass.Lights[i].PositionRange = Vec4(l.Position, l.Range);
        pass.Lights[i].Color = Vec4(l.Color * l.Intensity, 0.0f);
    }

    // Frustum + draw distance culling on the job system; compaction keeps draw order.
    m_Inside.resize(m_DrawList.size());
    u8* inside = m_Inside.data();
    const Vec3 eye = m_Camera.Position;
    const float drawDistance = m_Settings.DrawDistance;
    JobSystem::ParallelFor((u32)m_DrawList.size(), 512, [&](u32 begin, u32 end) {
        for (u32 i = begin; i < end; ++i) {
            const AABB& b = m_DrawList[i].WorldBounds;
            const float radius = Length(b.Size()) * 0.5f;
            const bool near = Distance(b.Center(), eye) - radius <= drawDistance;
            inside[i] = near && frustum.Intersects(b) ? 1 : 0;
        }
    });
    m_Visible.clear();
    for (size_t i = 0; i < m_DrawList.size(); ++i) {
        if (!inside[i]) { ++m_Stats.Culled; continue; }
        m_Visible.push_back(&m_DrawList[i]);
    }
    const RHI::BufferView instances = BuildBatches(m_Visible, m_Batches);

    RHI::ClearValues clear;
    clear.Color = clear.Depth = true;
    clear.Rgba[0] = m_Env.SkyHorizon.x;
    clear.Rgba[1] = m_Env.SkyHorizon.y;
    clear.Rgba[2] = m_Env.SkyHorizon.z;
    m_Device->BeginPass(m_HDR.RT, clear);
    static const Material s_DefaultMaterial;
    int twoSided = -1;
    const Material* bound = nullptr;
    for (const Batch& b : m_Batches) {
        const Material* mat = b.MaterialPtr ? b.MaterialPtr : &s_DefaultMaterial;
        if ((int)mat->DoubleSided != twoSided) {   // the list is sorted one-sided first
            twoSided = (int)mat->DoubleSided;
            m_Device->SetPipeline(twoSided ? m_P.LitTwoSided : m_P.Lit);
            m_Device->SetConstants(0, &pass, sizeof(pass));
            m_Device->SetTexture(1, m_ShadowMap.Depth, RHI::Sampler::ShadowCompare);   // always a depth texture
            bound = nullptr;
        }
        if (mat != bound) {
            bound = mat;
            BindMaterial(*mat);
        }
        b.MeshPtr->Bind(*m_Device);
        m_Device->SetVertexBuffer(1, {instances.Buffer, instances.Offset + b.First * sizeof(InstanceData), sizeof(InstanceData)});
        m_Device->DrawIndexed(b.IndexCount, b.Count, b.FirstIndex);
        m_Stats.Instances += b.Count;
        m_Stats.Triangles += b.IndexCount / 3 * b.Count;
    }

    SkyPass();
    TranslucentPass(pass, frustum);
    LinePass();
    m_Device->EndPass();
}

// Material constants + every map (missing maps get neutral defaults, so the
// shader never branches on texture presence except for normal mapping).
void Renderer::BindMaterial(const Material& mat) {
    ShaderTypes::Material m;
    m.Albedo = mat.Albedo;
    m.EmissiveMetallic = Vec4(mat.Emissive, mat.Metallic);
    m.Params = Vec4(mat.Roughness, mat.Unlit ? 1.0f : 0.0f, mat.Tiling.x, mat.Tiling.y);
    m.Maps = Vec4(mat.NormalMap ? mat.NormalScale : 0.0f, mat.OcclusionMap ? Clamp(mat.OcclusionStrength, 0.0f, 1.0f) : 0.0f,
                  mat.IsMasked() ? std::max(mat.AlphaCutoff, 1e-3f) : 0.0f, mat.DoubleSided ? 1.0f : 0.0f);
    m_Device->SetConstants(1, &m, sizeof(m));
    auto bind = [&](u32 slot, const Ref<Texture2D>& map, const Ref<Texture2D>& fallback) {
        const Texture2D* t = map ? map.get() : fallback.get();
        m_Device->SetTexture(slot, t->GetHandle(), t->GetSampler());
    };
    bind(0, mat.AlbedoMap, m_White);
    bind(2, mat.NormalMap, m_FlatNormal);
    bind(3, mat.MetallicRoughnessMap, m_White);
    bind(4, mat.OcclusionMap, m_White);
    bind(5, mat.EmissiveMap, m_White);
}

// Alpha-blended surfaces: after the opaque scene and the sky, sorted back to
// front, depth tested but not written. Each object is its own draw (sorting
// by distance breaks instancing, but translucent objects are few).
void Renderer::TranslucentPass(const ShaderTypes::LitPass& pass, const Frustum& frustum) {
    if (m_Translucent.empty()) return;
    const Vec3 eye = m_Camera.Position;
    m_Visible.clear();
    for (DrawItem& item : m_Translucent) {
        if (!frustum.Intersects(item.WorldBounds)) { ++m_Stats.Culled; continue; }
        item.Depth = LengthSq(item.WorldBounds.Center() - eye);
        m_Visible.push_back(&item);
    }
    if (m_Visible.empty()) return;
    std::sort(m_Visible.begin(), m_Visible.end(), [](const DrawItem* a, const DrawItem* b) { return a->Depth > b->Depth; });
    // Batches here keep the sorted order: only neighbours that match merge.
    const RHI::BufferView instances = BuildBatches(m_Visible, m_Batches);
    int twoSided = -1;
    const Material* bound = nullptr;
    for (const Batch& b : m_Batches) {
        const Material& mat = *b.MaterialPtr;
        if ((int)mat.DoubleSided != twoSided) {
            twoSided = (int)mat.DoubleSided;
            m_Device->SetPipeline(twoSided ? m_P.TranslucentTwoSided : m_P.Translucent);
            m_Device->SetConstants(0, &pass, sizeof(pass));
            m_Device->SetTexture(1, m_ShadowMap.Depth, RHI::Sampler::ShadowCompare);
            bound = nullptr;
        }
        if (&mat != bound) {
            bound = &mat;
            BindMaterial(mat);
        }
        b.MeshPtr->Bind(*m_Device);
        m_Device->SetVertexBuffer(1, {instances.Buffer, instances.Offset + b.First * sizeof(InstanceData), sizeof(InstanceData)});
        m_Device->DrawIndexed(b.IndexCount, b.Count, b.FirstIndex);
        m_Stats.Instances += b.Count;
        m_Stats.Triangles += b.IndexCount / 3 * b.Count;
    }
}

void Renderer::SkyPass() {
    ShaderTypes::Sky cb;
    cb.InvViewProjection = Inverse(m_Camera.ViewProjection());
    cb.CameraPos = Vec4(m_Camera.Position, 1.0f);
    cb.SunDirection = Vec4(Normalize(m_Sun.Direction), 0.0f);
    cb.SunColor = Vec4(m_Sun.Color * m_Sun.Intensity * SunTint(), 0.0f);
    cb.Zenith = Vec4(m_Env.SkyZenith, 0.0f);
    cb.Horizon = Vec4(m_Env.SkyHorizon, 0.0f);
    cb.Ground = Vec4(m_Env.SkyGround, 0.0f);
    cb.Params = Vec4(12.0f, 0.0f, 0.0f, 0.0f);
    m_Device->SetPipeline(m_P.Sky);
    m_Device->SetConstants(0, &cb, sizeof(cb));
    m_Device->Draw(3);
}

void Renderer::LinePass() {
    if (m_Lines.empty()) return;
    const RHI::BufferView v = m_Device->Transient(m_Lines.data(), m_Lines.size() * sizeof(DebugVertex), sizeof(DebugVertex));
    ShaderTypes::MatrixOnly cb{m_Camera.ViewProjection()};
    m_Device->SetPipeline(m_P.Line);
    m_Device->SetConstants(0, &cb, sizeof(cb));
    m_Device->SetVertexBuffer(0, v);
    m_Device->Draw((u32)m_Lines.size());
}

// =============================================================================
// Post processing
// =============================================================================
void Renderer::FullscreenPass(RHI::PipelineHandle pipeline) {
    m_Device->SetPipeline(pipeline);
    m_Device->Draw(3);
}

void Renderer::SSAOPass() {
    ShaderTypes::SSAO cb;
    cb.Projection = m_Camera.Projection;
    cb.InvProjection = Inverse(m_Camera.Projection);
    cb.Params = Vec4(1.0f / (float)m_RenderWidth, 1.0f / (float)m_RenderHeight, m_Settings.AORadius, 0.0f);
    m_Device->BeginPass(m_AO.RT);
    m_Device->SetPipeline(m_P.SSAO);
    m_Device->SetConstants(0, &cb, sizeof(cb));
    m_Device->SetTexture(0, m_Resolve.Depth, RHI::Sampler::PointClamp);
    m_Device->Draw(3);
    m_Device->EndPass();

    ShaderTypes::Texel blur{Vec4(1.0f / (float)m_AO.Width, 1.0f / (float)m_AO.Height, 0, 0)};
    m_Device->BeginPass(m_AOBlur.RT);
    m_Device->SetPipeline(m_P.Blur);
    m_Device->SetConstants(0, &blur, sizeof(blur));
    m_Device->SetTexture(0, m_AO.Color, RHI::Sampler::LinearClamp);
    m_Device->Draw(3);
    m_Device->EndPass();
}

void Renderer::BloomPass() {
    // Downsample chain (first pass thresholds the HDR scene).
    RHI::TextureHandle src = m_Resolve.Color;
    Vec2 texel{1.0f / (float)m_RenderWidth, 1.0f / (float)m_RenderHeight};
    for (size_t i = 0; i < m_BloomMips.size(); ++i) {
        const Target& dst = m_BloomMips[i];
        ShaderTypes::BloomDown cb{Vec4(texel.x, texel.y, i == 0 ? 1.0f : 0.0f, m_Settings.BloomThreshold)};
        m_Device->BeginPass(dst.RT);
        m_Device->SetPipeline(m_P.BloomDown);
        m_Device->SetConstants(0, &cb, sizeof(cb));
        m_Device->SetTexture(0, src, RHI::Sampler::LinearClamp);
        m_Device->Draw(3);
        m_Device->EndPass();
        src = dst.Color;
        texel = {1.0f / (float)dst.Width, 1.0f / (float)dst.Height};
    }
    // Upsample back up, adding each level onto the next larger one.
    for (size_t i = m_BloomMips.size() - 1; i > 0; --i) {
        const Target& s = m_BloomMips[i];
        ShaderTypes::Texel cb{Vec4(1.0f / (float)s.Width, 1.0f / (float)s.Height, 0, 0)};
        m_Device->BeginPass(m_BloomMips[i - 1].RT);
        m_Device->SetPipeline(m_P.BloomUp);
        m_Device->SetConstants(0, &cb, sizeof(cb));
        m_Device->SetTexture(0, s.Color, RHI::Sampler::LinearClamp);
        m_Device->Draw(3);
        m_Device->EndPass();
    }
}

// Eye adaptation: meter the scene (log2 luminance, 64x64 -> 8x8 -> 1 with
// center weighting) and move last frame's value toward it, frame-rate
// independently. Everything stays on the GPU: no read-back stalls.
void Renderer::ExposurePass() {
    using Clock = std::chrono::steady_clock;
    const double now = std::chrono::duration<double>(Clock::now().time_since_epoch()).count();
    const float dt = m_LastFrameTime > 0.0 ? (float)Clamp(now - m_LastFrameTime, 0.0, 0.25) : 0.0f;
    m_LastFrameTime = now;

    ShaderTypes::Luminance cb{Vec4(0.0f, 0.0f, 1.0f / 256.0f, 1.0f / 256.0f)};   // 4x4 taps per 64x64 texel
    m_Device->BeginPass(m_Lum.RT);
    m_Device->SetPipeline(m_P.LumDown);
    m_Device->SetConstants(0, &cb, sizeof(cb));
    m_Device->SetTexture(0, m_Resolve.Color, RHI::Sampler::LinearClamp);
    m_Device->Draw(3);
    m_Device->EndPass();

    m_Device->BeginPass(m_LumSmall.RT);
    m_Device->SetPipeline(m_P.LumAverage);
    m_Device->SetTexture(0, m_Lum.Color, RHI::Sampler::PointClamp);
    m_Device->Draw(3);
    m_Device->EndPass();

    const u32 prev = m_AdaptIndex;
    m_AdaptIndex ^= 1u;
    cb.Params.x = m_AdaptValid ? 1.0f - std::exp(-dt * std::max(m_Settings.AutoExposureSpeed, 0.01f)) : 1.0f;
    m_Device->BeginPass(m_Adapted[m_AdaptIndex].RT);
    m_Device->SetPipeline(m_P.LumAdapt);
    m_Device->SetConstants(0, &cb, sizeof(cb));
    m_Device->SetTexture(0, m_LumSmall.Color, RHI::Sampler::PointClamp);
    m_Device->SetTexture(1, m_Adapted[prev].Color, RHI::Sampler::PointClamp);
    m_Device->Draw(3);
    m_Device->EndPass();
    m_AdaptValid = true;
}

void Renderer::PostPass() {
    // Resolve MSAA -> single-sample HDR color + depth textures.
    m_Device->Resolve(m_HDR.RT, m_Resolve.RT);

    const GraphicsSettings& gs = m_Settings;
    if (gs.AmbientOcclusion) SSAOPass();
    const bool bloom = gs.Bloom && gs.BloomIntensity > 0.0f;
    if (bloom) BloomPass();
    if (gs.AutoExposure) ExposurePass();
    else m_AdaptValid = false;   // re-enabling adapts instantly

    const bool fxaa = gs.FXAA();
    const bool upscale = m_RenderWidth != m_Width || m_RenderHeight != m_Height;
    const bool sharpen = gs.Sharpness > 0.001f;

    // ---- composite: HDR -> LDR ----
    ShaderTypes::Composite c;
    const Mat4 viewProj = m_Camera.ViewProjection();
    c.InvViewProj = Inverse(viewProj);
    c.PrevViewProj = m_PrevViewProj;
    c.A = Vec4(m_Env.Exposure * gs.Exposure, (float)gs.Tonemapper, gs.Contrast, gs.Saturation);
    c.B = Vec4(gs.Temperature, gs.Gamma, gs.Vignette, gs.FilmGrain);
    c.C = Vec4(gs.ChromaticAberration, bloom ? gs.BloomIntensity : 0.0f, gs.AmbientOcclusion ? gs.AOIntensity : 0.0f,
               gs.MotionBlur && m_HasPrevFrame ? gs.MotionBlurStrength : 0.0f);
    // Auto exposure: the metered average (log2 luminance) is brought to the
    // key value. 0.32 keeps a daylight scene where manual exposure 1.0 puts
    // it; the metering range limits adaptation to about 5x brighter (night
    // stays night-like) and 18x darker. Compensation is in EV (stops).
    c.D = Vec4(m_Time, gs.AutoExposure ? 1.0f : 0.0f, 0.32f * std::exp2(gs.ExposureCompensation), 0.0f);
    c.E = Vec4(-4.0f, 2.5f, 0.0f, 0.0f);
    BeginOutputPass(fxaa || upscale || sharpen ? m_LDR[0].RT : RHI::RenderTargetHandle{});
    m_Device->SetPipeline(m_P.Composite);
    m_Device->SetConstants(0, &c, sizeof(c));
    m_Device->SetTexture(0, m_Resolve.Color, RHI::Sampler::LinearClamp);
    m_Device->SetTexture(1, m_Resolve.Depth, RHI::Sampler::PointClamp);
    m_Device->SetTexture(2, gs.AmbientOcclusion ? m_AOBlur.Color : m_White->GetHandle(), RHI::Sampler::LinearClamp);
    m_Device->SetTexture(3, bloom ? m_BloomMips[0].Color : m_Black->GetHandle(), RHI::Sampler::LinearClamp);
    m_Device->SetTexture(4, gs.AutoExposure ? m_Adapted[m_AdaptIndex].Color : m_Black->GetHandle(), RHI::Sampler::PointClamp);
    m_Device->Draw(3);
    m_Device->EndPass();

    // ---- LDR chain: FXAA (internal) -> upscale (output) -> sharpen (output) ----
    const Target* current = &m_LDR[0];
    if (fxaa) {
        const bool last = !upscale && !sharpen;
        ShaderTypes::Texel cb{Vec4(1.0f / (float)m_RenderWidth, 1.0f / (float)m_RenderHeight, 0, 0)};
        BeginOutputPass(last ? RHI::RenderTargetHandle{} : m_LDR[1].RT);
        m_Device->SetPipeline(m_P.FXAA);
        m_Device->SetConstants(0, &cb, sizeof(cb));
        m_Device->SetTexture(0, current->Color, RHI::Sampler::LinearClamp);
        m_Device->Draw(3);
        m_Device->EndPass();
        current = &m_LDR[1];
    }
    if (upscale) {
        // Supersampling (scale > 1) always uses the bilinear downsample.
        const bool down = m_RenderWidth > m_Width;
        const float mode = down || gs.Upscaler == GraphicsSettings::UpscaleBilinear ? 0.0f : 1.0f;
        ShaderTypes::Upscale cb{Vec4((float)m_RenderWidth, (float)m_RenderHeight, mode, 0)};
        BeginOutputPass(sharpen ? m_Out.RT : RHI::RenderTargetHandle{});
        m_Device->SetPipeline(m_P.Upscale);
        m_Device->SetConstants(0, &cb, sizeof(cb));
        m_Device->SetTexture(0, current->Color, RHI::Sampler::LinearClamp);
        m_Device->Draw(3);
        m_Device->EndPass();
        current = &m_Out;
    }
    if (sharpen) {
        ShaderTypes::Sharpen cb{Vec4(1.0f / (float)current->Width, 1.0f / (float)current->Height, gs.Sharpness, 0)};
        BeginOutputPass({});
        m_Device->SetPipeline(m_P.Sharpen);
        m_Device->SetConstants(0, &cb, sizeof(cb));
        m_Device->SetTexture(0, current->Color, RHI::Sampler::LinearClamp);
        m_Device->Draw(3);
        m_Device->EndPass();
    }

    m_PrevViewProj = viewProj;
    m_HasPrevFrame = true;
    m_Time += 1.0f / 60.0f;
    if (m_Time > 1000.0f) m_Time = 0.0f;
}

// --- debug drawing ---------------------------------------------------------------
void Renderer::DrawLine(const Vec3& a, const Vec3& b, const Vec4& color) {
    m_Lines.push_back({a, color});
    m_Lines.push_back({b, color});
}

void Renderer::DrawAABB(const AABB& box, const Vec4& color) {
    const Vec3& n = box.Min;
    const Vec3& x = box.Max;
    const Vec3 c[8] = {{n.x, n.y, n.z}, {x.x, n.y, n.z}, {x.x, x.y, n.z}, {n.x, x.y, n.z},
                       {n.x, n.y, x.z}, {x.x, n.y, x.z}, {x.x, x.y, x.z}, {n.x, x.y, x.z}};
    const int e[12][2] = {{0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6}, {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    for (const auto& edge : e) DrawLine(c[edge[0]], c[edge[1]], color);
}

void Renderer::DrawWireSphere(const Vec3& center, float radius, const Vec4& color) {
    constexpr int Segments = 24;
    for (int axis = 0; axis < 3; ++axis) {
        for (int i = 0; i < Segments; ++i) {
            const float a0 = TWO_PI * i / Segments, a1 = TWO_PI * (i + 1) / Segments;
            auto point = [&](float a) {
                const float c = std::cos(a) * radius, s = std::sin(a) * radius;
                if (axis == 0) return center + Vec3(0, c, s);
                if (axis == 1) return center + Vec3(c, 0, s);
                return center + Vec3(c, s, 0);
            };
            DrawLine(point(a0), point(a1), color);
        }
    }
}

void Renderer::DrawAxes(const Mat4& t, float size) {
    const Vec3 o = t.TransformPoint(Vec3(0.0f));
    DrawLine(o, t.TransformPoint({size, 0, 0}), {1, 0, 0, 1});
    DrawLine(o, t.TransformPoint({0, size, 0}), {0, 1, 0, 1});
    DrawLine(o, t.TransformPoint({0, 0, size}), {0, 0, 1, 1});
}

} // namespace Lapis
