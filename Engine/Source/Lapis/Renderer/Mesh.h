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

// A range of a mesh's indices drawn with one material slot (a "section" in
// Unreal terms). Imported models get one per distinct material.
struct SubMesh {
    u32 FirstIndex = 0;
    u32 IndexCount = 0;
    u32 MaterialSlot = 0;
};

// CPU-side mesh data. Kept separate from Mesh so loaders and generators can
// be unit-tested without a GPU.
struct MeshData {
    std::vector<Vertex>  Vertices;
    std::vector<u32>     Indices;     // triangle list, counter-clockwise front faces
    std::vector<SubMesh> SubMeshes;   // empty = one part covering every index

    AABB ComputeBounds() const;
    void RecalculateNormals();     // smooth normals from triangle faces
};

struct Material;

// GPU mesh: an indexed triangle list.
class Mesh : NonCopyable {
public:
    explicit Mesh(const MeshData& data, const std::string& name = "Mesh");

    // Binds the vertex (slot 0) and index buffers on the device.
    void Bind(RHI::Device& device) const;

    const AABB& GetBounds() const { return m_Bounds; }
    u32 GetIndexCount() const { return m_IndexCount; }
    u32 GetVertexCount() const { return m_VertexCount; }
    const std::string& GetName() const { return m_Name; }

    // Parts of the mesh (always at least one).
    const std::vector<SubMesh>& GetSubMeshes() const { return m_SubMeshes; }
    // Materials that came with the model (one per slot; empty for primitives
    // and formats without materials). Drawn when the renderer gets no material.
    const std::vector<Ref<Material>>& GetMaterials() const { return m_Materials; }
    void SetMaterials(std::vector<Ref<Material>> materials) { m_Materials = std::move(materials); }
    bool HasMaterials() const { return !m_Materials.empty(); }

    // CPU copy of the triangles for picking and raycasts. Only kept while
    // SetRetainGeometry(true) is on (the editor); games don't pay for it.
    static void SetRetainGeometry(bool retain);
    bool HasGeometry() const { return !m_Indices.empty(); }
    // Nearest hit along origin + dir * t in mesh space (dir need not be normalized).
    bool Raycast(const Vec3& origin, const Vec3& dir, float& t) const;

private:
    RHI::OwnedBuffer m_VertexBuffer, m_IndexBuffer;   // released automatically (RAII)
    u32  m_IndexCount = 0;
    u32  m_VertexCount = 0;
    AABB m_Bounds;
    std::string m_Name;
    std::vector<SubMesh> m_SubMeshes;
    std::vector<Ref<Material>> m_Materials;
    std::vector<Vec3> m_Positions;   // retained geometry (see SetRetainGeometry)
    std::vector<u32>  m_Indices;
};

// Procedural primitives (all unit sized, centered at the origin).
namespace MeshFactory {
    MeshData Cube(float size = 1.0f);
    MeshData Plane(float size = 1.0f, u32 subdivisions = 1, float uvScale = 1.0f);
    MeshData Sphere(float radius = 0.5f, u32 segments = 32, u32 rings = 16);
}

} // namespace Lapis
