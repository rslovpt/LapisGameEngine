#pragma once
// glTF 2.0 loader (.glb binary and .gltf + .bin / data URIs), no dependencies.
//
// The whole scene (all nodes, their transforms and all triangle primitives)
// is flattened into one MeshData. Each primitive's material base color
// (baseColorFactor) is multiplied into the vertex colors, so multi-material
// models made in Blender keep their colors while drawing as a single mesh
// (and batch/instance well). Textures are not loaded yet.

#include <optional>
#include <string>
#include <vector>

#include "Lapis/Renderer/Mesh.h"

namespace Lapis::GltfLoader {

struct Info {
    size_t Primitives = 0, Materials = 0, Nodes = 0;
    float  Roughness = 0.5f, Metallic = 0.0f;   // area-weighted average over the materials
    std::string Error;                          // set when loading fails
};

std::optional<MeshData> Load(const std::string& path, Info* info = nullptr);
// Parses an in-memory .glb (or .gltf JSON when `data` starts with '{').
// baseDir resolves external buffers of .gltf files.
std::optional<MeshData> Parse(const std::vector<unsigned char>& data, const std::string& baseDir, Info* info = nullptr);

} // namespace Lapis::GltfLoader
