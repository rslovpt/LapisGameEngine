#pragma once
// glTF 2.0 loader (.glb binary and .gltf + .bin / data URIs), no dependencies.
//
// The whole scene (all nodes, their transforms and all triangle primitives)
// is flattened into one MeshData with one SubMesh per material slot.
// Materials that differ only in their base color share a slot: the base color
// factor is baked into the vertex colors, so a Blender model with ten flat
// colored materials still draws in one instanced draw call. Textures (base
// color, metallic-roughness, normal, occlusion, emissive) are returned as
// references to embedded images or to files next to the model; the
// AssetManager decodes them (PNG / JPEG) and builds the Materials.
//
// Not imported (yet): skins, animations, morph targets, cameras, lights,
// TEXCOORD_1, KHR_texture_transform. Draco / meshopt compressed files are
// rejected with a message (re-export without compression).

#include <optional>
#include <string>
#include <vector>

#include "Lapis/Renderer/Material.h"
#include "Lapis/Renderer/Mesh.h"
#include "Lapis/Renderer/Texture.h"

namespace Lapis::GltfLoader {

struct Info {
    size_t Primitives = 0, Materials = 0, Nodes = 0, Images = 0;
    float  Roughness = 0.5f, Metallic = 0.0f;   // area-weighted average over the materials
    std::string Error;                          // set when loading fails
    std::vector<std::string> Warnings;          // features that were skipped
};

struct TextureRef {
    int           Image = -1;                   // index into Model::Images, -1 = no texture
    TextureWrap   Wrap = TextureWrap::Repeat;
    TextureFilter Filter = TextureFilter::Trilinear;
    bool Valid() const { return Image >= 0; }
    bool operator==(const TextureRef& o) const { return Image == o.Image && Wrap == o.Wrap && Filter == o.Filter; }
};

// One material slot (glTF metallic-roughness material without its base color
// factor, which is in the vertex colors).
struct MaterialInfo {
    std::string Name;
    float      Roughness = 1.0f, Metallic = 1.0f;   // glTF factors
    Vec3       Emissive{0.0f};                      // linear (KHR_materials_emissive_strength applied)
    float      NormalScale = 1.0f, OcclusionStrength = 1.0f, AlphaCutoff = 0.5f;
    AlphaMode  Alpha = AlphaMode::Opaque;
    bool       DoubleSided = false, Unlit = false;
    TextureRef BaseColor, MetallicRoughness, Normal, Occlusion, EmissiveMap;

    bool SameSurface(const MaterialInfo& o) const;  // everything but the name
};

struct ImageInfo {
    std::string Name;
    std::string Uri;                     // file relative to the model's folder ("" if embedded)
    std::vector<unsigned char> Data;     // embedded bytes (buffer view or data URI)
};

struct Model {
    MeshData Mesh;                       // SubMesh::MaterialSlot indexes Materials
    std::vector<MaterialInfo> Materials;
    std::vector<ImageInfo> Images;
};

std::optional<Model> LoadModel(const std::string& path, Info* info = nullptr);
// Parses an in-memory .glb (or .gltf JSON when `data` starts with '{').
// baseDir resolves external buffers of .gltf files.
std::optional<Model> ParseModel(const std::vector<unsigned char>& data, const std::string& baseDir, Info* info = nullptr);

// Files a .gltf references (buffers, images) as paths relative to its
// folder, for copying a model into a project. Empty for .glb / errors.
std::vector<std::string> ExternalFiles(const std::string& path);

// Geometry only (the Model's mesh).
std::optional<MeshData> Load(const std::string& path, Info* info = nullptr);
std::optional<MeshData> Parse(const std::vector<unsigned char>& data, const std::string& baseDir, Info* info = nullptr);

} // namespace Lapis::GltfLoader
