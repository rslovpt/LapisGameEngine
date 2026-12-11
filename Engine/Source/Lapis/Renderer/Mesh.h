#pragma once

#include <string>
#include <vector>

#include "Lapis/Core/Base.h"
#include "Lapis/Math/Geometry.h"
#include "Lapis/RHI/RHI.h"

namespace Lapis {

// 0..1 RGBA -> 4 bytes (R in the lowest byte, matching an RGBA8 vertex attribute).
inline u32 PackColor(const Vec4& c) {
    auto b = [](float v) { return (u32)(Clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); };
    return b(c.x) | (b(c.y) << 8) | (b(c.z) << 16) | (b(c.w) << 24);
}

// 36 bytes. The color is packed (RGBA8) instead of 4 floats: 25% less vertex
// memory on the GPU and in every upload.
struct Vertex {
    Vec3 Position;
    Vec3 Normal;
    Vec2 UV;
    u32  Color = 0xFFFFFFFFu;   // sRGB RGBA8, multiplies the material (imported models bake material colors here)
};
static_assert(sizeof(Vertex) == 36, "Vertex layout must stay packed");

// CPU-side mesh data. Kept separate from Mesh so loaders and generators can
// be unit-tested without a GPU.
struct MeshData {
    std::vector<Vertex> Vertices;
    std::vector<u32>    Indices;   // triangle list, counter-clockwise front faces

    AABB ComputeBounds() const;
    void RecalculateNormals();     // smooth normals from triangle faces
};

// GPU mesh: an indexed triangle list.
class Mesh : NonCopyable {
public:
    explicit Mesh(const MeshData& data, const std::string& name = "Mesh");

    // Binds the vertex (slot 0) and index buffers on the device.
    void Bind(RHI::Device& device) const;

    const AABB& GetBounds() const { return m_Bounds; }
    u32 GetIndexCount() const { return m_IndexCount; }
    const std::string& GetName() const { return m_Name; }

private:
    RHI::OwnedBuffer m_VertexBuffer, m_IndexBuffer;   // released automatically (RAII)
    u32  m_IndexCount = 0;
    AABB m_Bounds;
    std::string m_Name;
};

// Procedural primitives (all unit sized, centered at the origin).
namespace MeshFactory {
    MeshData Cube(float size = 1.0f);
    MeshData Plane(float size = 1.0f, u32 subdivisions = 1, float uvScale = 1.0f);
    MeshData Sphere(float radius = 0.5f, u32 segments = 32, u32 rings = 16);
}

} // namespace Lapis
