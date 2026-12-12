#pragma once
// Loads and caches GPU assets by name. Names are either built-ins
// ("Cube", "Sphere", "Plane", "Checker", "White") or paths relative to the
// asset root (a project's Content folder).

#include <optional>
#include <string>
#include <unordered_map>

#include "Lapis/Renderer/Material.h"
#include "Lapis/Renderer/Mesh.h"
#include "Lapis/Renderer/Texture.h"

namespace Lapis {

class AssetManager : NonCopyable {
public:
    explicit AssetManager(std::string root = ".") : m_Root(std::move(root)) {}

    void SetRoot(const std::string& root) { m_Root = root; }
    const std::string& GetRoot() const { return m_Root; }

    // Absolute paths are returned unchanged; others are joined to the root.
    std::string Resolve(const std::string& path) const;

    // Meshes: built-ins, .obj, .glb / .gltf. glTF models come with their
    // materials and textures (Mesh::GetMaterials).
    Ref<Mesh>      GetMesh(const std::string& name);
    // Textures: built-ins or image files (PNG, JPEG, TGA, BMP). Data maps
    // (normal, metallic-roughness, occlusion) are not sRGB: pass srgb = false.
    Ref<Texture2D> GetTexture(const std::string& name, bool srgb = true);
    std::optional<std::string> ReadText(const std::string& path) const;

    // Shared material with exactly these settings (albedo white; per-object
    // color goes into MeshRendererComponent::Tint). Objects that share a
    // material and mesh are drawn together in one instanced draw call.
    Ref<Material> GetSharedMaterial(const Material& settings);
    Ref<Material> GetSharedMaterial(const std::string& texture, float roughness, float metallic, const Vec3& emissive,
                                    const Vec2& tiling, bool unlit, bool castShadows, float alpha = 1.0f);

    void Clear() { m_Meshes.clear(); m_Textures.clear(); m_Materials.clear(); }
    // Forgets a cached mesh / texture (and a model's embedded textures) so the
    // next Get reloads it (file changed on disk).
    void Evict(const std::string& name);
    size_t MeshCount() const { return m_Meshes.size(); }
    size_t TextureCount() const { return m_Textures.size(); }

private:
    Ref<Mesh> LoadGltf(const std::string& name);
    static std::string TextureKey(const std::string& name, const TextureSpec& spec);

    std::string m_Root;
    std::unordered_map<std::string, Ref<Mesh>> m_Meshes;
    std::unordered_map<std::string, Ref<Texture2D>> m_Textures;
    std::unordered_map<std::string, Ref<Material>> m_Materials;
};

} // namespace Lapis
