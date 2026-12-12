#pragma once

#include <string>

#include "Lapis/Core/Base.h"
#include "Lapis/Math/Math.h"
#include "Lapis/Renderer/Texture.h"

namespace Lapis {

// How a surface treats alpha (Unreal's "Blend Mode", glTF's alphaMode).
enum class AlphaMode : u8 {
    Opaque,        // alpha ignored
    Masked,        // cut out where alpha < AlphaCutoff (foliage, fences); casts cut-out shadows
    Translucent,   // alpha blended, drawn after opaque geometry back to front; no shadows
};

// Surface description for the built-in lit shader (metallic-roughness PBR,
// the glTF 2.0 material model). Every map is optional.
struct Material {
    std::string    Name = "Material";
    Vec4           Albedo{1.0f, 1.0f, 1.0f, 1.0f};  // sRGB color (alpha = opacity), multiplied with AlbedoMap
    Ref<Texture2D> AlbedoMap;                       // sRGB
    Ref<Texture2D> NormalMap;                       // tangent space, +Y up (OpenGL / glTF convention), linear
    Ref<Texture2D> MetallicRoughnessMap;            // glTF packing: G = roughness, B = metallic (linear), scales the factors
    Ref<Texture2D> OcclusionMap;                    // R = ambient occlusion (linear)
    Ref<Texture2D> EmissiveMap;                     // sRGB, multiplied with Emissive
    Vec2           Tiling{1.0f, 1.0f};
    Vec3           Emissive{0.0f};                  // linear HDR emission
    float          Metallic  = 0.0f;                // 0 = dielectric, 1 = metal (tints specular)
    float          Roughness = 0.5f;                // 0 = mirror-sharp highlight, 1 = very broad
    float          NormalScale = 1.0f;              // strength of NormalMap
    float          OcclusionStrength = 1.0f;        // strength of OcclusionMap
    float          AlphaCutoff = 0.5f;              // AlphaMode::Masked
    AlphaMode      Blend = AlphaMode::Opaque;
    bool           DoubleSided = false;             // no back-face culling; back faces are lit from their side
    bool           CastShadows = true;
    bool           Unlit = false;

    bool IsTranslucent() const { return Blend == AlphaMode::Translucent; }
    bool IsMasked() const { return Blend == AlphaMode::Masked; }

    static Ref<Material> Create(const std::string& name, const Vec4& albedo, float roughness = 0.5f, float metallic = 0.0f) {
        auto m = CreateRef<Material>();
        m->Name = name;
        m->Albedo = albedo;
        m->Roughness = roughness;
        m->Metallic = metallic;
        return m;
    }
};

const char* AlphaModeName(AlphaMode mode);              // "Opaque", "Masked", "Translucent"
AlphaMode   ParseAlphaMode(const std::string& name);    // case-insensitive, unknown -> Opaque

} // namespace Lapis
