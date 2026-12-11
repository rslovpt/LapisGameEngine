#pragma once
// Wavefront OBJ loader: positions, UVs, normals, polygon faces (fan
// triangulated), negative indices, per-vertex colors (`v x y z r g b`) and
// material diffuse colors (`usemtl` + `Kd`/`d` from the .mtl file). Colors are
// baked into the vertex colors, like the glTF loader does, so multi-material
// models (e.g. from Blender) keep their colors while drawing as one mesh.
// Smooth normals are generated if missing.
//
// Parsing is locale-independent (std::from_chars) and works on string views
// of the file text: no per-line or per-token allocations.

#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

#include "Lapis/Renderer/Mesh.h"

namespace Lapis::ObjLoader {

// Material name -> diffuse color (sRGB, alpha from `d` / `Tr`).
using MaterialColors = std::unordered_map<std::string, Vec4>;

MaterialColors ParseMtl(std::string_view mtlText);
std::optional<MeshData> Parse(std::string_view objText, const MaterialColors* materials = nullptr);
// Loads the file and every material library it references (`mtllib`).
std::optional<MeshData> Load(const std::string& path);

} // namespace Lapis::ObjLoader
