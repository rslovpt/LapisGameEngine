#include "Lapis/Assets/AssetManager.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <string_view>

#include "Lapis/Assets/GltfLoader.h"
#include "Lapis/Assets/ImageLoader.h"
#include "Lapis/Assets/ObjLoader.h"
#include "Lapis/Core/FileSystem.h"
#include "Lapis/Core/JobSystem.h"
#include "Lapis/Core/Log.h"

namespace Lapis {

namespace {
bool IsGltf(std::string_view name) {
    auto endsWith = [&](std::string_view ext) {
        if (name.size() < ext.size()) return false;
        for (size_t i = 0; i < ext.size(); ++i)
            if (std::tolower((unsigned char)name[name.size() - ext.size() + i]) != ext[i]) return false;
        return true;
    };
    return endsWith(".glb") || endsWith(".gltf");
}
} // namespace

std::string AssetManager::Resolve(const std::string& path) const {
    const std::filesystem::path p(path);
    if (p.is_absolute() || m_Root.empty()) return path;
    return (std::filesystem::path(m_Root) / p).lexically_normal().string();
}

Ref<Mesh> AssetManager::GetMesh(const std::string& name) {
    if (auto it = m_Meshes.find(name); it != m_Meshes.end()) return it->second;

    Ref<Mesh> mesh;
    if (name == "Cube")        mesh = CreateRef<Mesh>(MeshFactory::Cube(), name);
    else if (name == "Sphere") mesh = CreateRef<Mesh>(MeshFactory::Sphere(), name);
    else if (name == "Plane")  mesh = CreateRef<Mesh>(MeshFactory::Plane(), name);
    else if (IsGltf(name))     mesh = LoadGltf(name);
    else if (auto data = ObjLoader::Load(Resolve(name))) mesh = CreateRef<Mesh>(*data, name);

    if (!mesh) {
        LAPIS_ERROR("Assets: mesh '{}' not found - using Cube", name);
        mesh = GetMesh("Cube");
    }
    m_Meshes[name] = mesh;
    return mesh;
}

std::string AssetManager::TextureKey(const std::string& name, const TextureSpec& spec) {
    if (spec.SRGB && spec.Wrap == TextureWrap::Repeat && spec.Filter == TextureFilter::Trilinear) return name;
    return Format("{}|{}{}{}", name, spec.SRGB ? "s" : "l", (int)spec.Wrap, (int)spec.Filter);
}

void AssetManager::Evict(const std::string& name) {
    m_Meshes.erase(name);
    const std::string embedded = name + "#";
    for (auto it = m_Textures.begin(); it != m_Textures.end();) {
        const std::string& key = it->first;
        const bool same = key == name || key.rfind(name + "|", 0) == 0 || key.rfind(embedded, 0) == 0;
        it = same ? m_Textures.erase(it) : std::next(it);
    }
}

// glTF: geometry + one material per slot. The images the materials use are
// read and decoded on the job system (PNG / JPEG decoding is most of the
// load time), then uploaded here on the calling (graphics) thread.
Ref<Mesh> AssetManager::LoadGltf(const std::string& name) {
    GltfLoader::Info info;
    auto model = GltfLoader::LoadModel(Resolve(name), &info);
    if (!model) return nullptr;
    auto mesh = CreateRef<Mesh>(model->Mesh, name);

    // Every (image, color space, sampler) combination the materials need.
    struct Request { int Image; TextureSpec Spec; std::string Key; Ref<Texture2D> Texture; };
    std::vector<Request> requests;
    const std::string folder = std::filesystem::path(name).parent_path().generic_string();
    auto imageName = [&](int image) {
        const GltfLoader::ImageInfo& im = model->Images[(size_t)image];
        if (!im.Uri.empty()) return (std::filesystem::path(folder) / im.Uri).lexically_normal().generic_string();
        return name + "#" + std::to_string(image);
    };
    auto request = [&](const GltfLoader::TextureRef& ref, bool srgb) -> int {
        if (!ref.Valid() || ref.Image >= (int)model->Images.size()) return -1;
        TextureSpec spec;
        spec.SRGB = srgb;
        spec.Wrap = ref.Wrap;
        spec.Filter = ref.Filter;
        const std::string key = TextureKey(imageName(ref.Image), spec);
        for (size_t i = 0; i < requests.size(); ++i) if (requests[i].Key == key) return (int)i;
        requests.push_back({ref.Image, spec, key, nullptr});
        if (auto it = m_Textures.find(key); it != m_Textures.end()) requests.back().Texture = it->second;
        return (int)requests.size() - 1;
    };
    struct Maps { int Base, MR, Normal, Occlusion, Emissive; };
    std::vector<Maps> maps;
    for (const GltfLoader::MaterialInfo& mi : model->Materials)
        maps.push_back({request(mi.BaseColor, true), request(mi.MetallicRoughness, false), request(mi.Normal, false),
                        request(mi.Occlusion, false), request(mi.EmissiveMap, true)});

    // Decode the images that are not cached yet, in parallel.
    std::vector<int> toDecode;
    for (const Request& r : requests)
        if (!r.Texture && std::find(toDecode.begin(), toDecode.end(), r.Image) == toDecode.end()) toDecode.push_back(r.Image);
    std::vector<std::optional<Image>> decoded(model->Images.size());
    std::vector<std::string> errors(model->Images.size());
    JobSystem::ParallelFor((u32)toDecode.size(), 1, [&](u32 begin, u32 end) {
        for (u32 i = begin; i < end; ++i) {
            const int image = toDecode[i];
            const GltfLoader::ImageInfo& im = model->Images[(size_t)image];
            if (!im.Uri.empty()) {
                const auto bytes = FileSystem::ReadBinary(Resolve(imageName(image)));
                if (bytes) decoded[(size_t)image] = ImageLoader::Decode(bytes->data(), bytes->size(), &errors[(size_t)image]);
                else errors[(size_t)image] = "file not found";
            } else {
                decoded[(size_t)image] = ImageLoader::Decode(im.Data.data(), im.Data.size(), &errors[(size_t)image]);
            }
        }
    });
    for (Request& r : requests) {
        if (r.Texture) continue;
        const auto& img = decoded[(size_t)r.Image];
        if (!img) {
            LAPIS_ERROR("Assets: {}: texture '{}' could not be loaded: {}", name, imageName(r.Image), errors[(size_t)r.Image]);
            continue;
        }
        r.Texture = CreateRef<Texture2D>(*img, r.Spec);
        r.Texture->SetPath(imageName(r.Image));
        m_Textures[r.Key] = r.Texture;
    }

    std::vector<Ref<Material>> materials;
    auto texture = [&](int request) { return request >= 0 ? requests[(size_t)request].Texture : nullptr; };
    for (size_t i = 0; i < model->Materials.size(); ++i) {
        const GltfLoader::MaterialInfo& mi = model->Materials[i];
        auto m = CreateRef<Material>();
        m->Name = mi.Name;
        m->Roughness = mi.Roughness;
        m->Metallic = mi.Metallic;
        m->Emissive = mi.Emissive;
        m->NormalScale = mi.NormalScale;
        m->OcclusionStrength = mi.OcclusionStrength;
        m->AlphaCutoff = mi.AlphaCutoff;
        m->Blend = mi.Alpha;
        m->DoubleSided = mi.DoubleSided;
        m->Unlit = mi.Unlit;
        m->AlbedoMap = texture(maps[i].Base);
        m->MetallicRoughnessMap = texture(maps[i].MR);
        m->NormalMap = texture(maps[i].Normal);
        m->OcclusionMap = texture(maps[i].Occlusion);
        m->EmissiveMap = texture(maps[i].Emissive);
        // An emissive map with a zero factor would stay black: glTF exporters
        // always write the factor, but be forgiving.
        if (m->EmissiveMap && m->Emissive.x + m->Emissive.y + m->Emissive.z == 0.0f) m->Emissive = Vec3(1.0f);
        materials.push_back(std::move(m));
    }
    mesh->SetMaterials(std::move(materials));
    LAPIS_INFO("Assets: {} ({} vertices, {} triangles, {} parts, {} textures)", name, mesh->GetVertexCount(),
               mesh->GetIndexCount() / 3, mesh->GetSubMeshes().size(), requests.size());
    return mesh;
}

Ref<Texture2D> AssetManager::GetTexture(const std::string& name, bool srgb) {
    TextureSpec spec;
    spec.SRGB = srgb;
    const std::string key = TextureKey(name, spec);
    if (auto it = m_Textures.find(key); it != m_Textures.end()) return it->second;

    Ref<Texture2D> tex;
    if (name == "White") tex = Texture2D::CreateSolid({1, 1, 1, 1});
    else if (name == "Checker") tex = Texture2D::CreateChecker(256, 8, {0.92f, 0.92f, 0.92f, 1}, {0.62f, 0.62f, 0.66f, 1});
    else if (auto img = ImageLoader::Load(Resolve(name))) tex = CreateRef<Texture2D>(*img, spec);

    if (!tex) {
        LAPIS_ERROR("Assets: texture '{}' not found - using Checker", name);
        tex = GetTexture("Checker");
    } else {
        tex->SetPath(name);
    }
    m_Textures[key] = tex;
    return tex;
}

Ref<Material> AssetManager::GetSharedMaterial(const Material& s) {
    auto path = [](const Ref<Texture2D>& t) { return t ? (t->GetPath().empty() ? Format("{}", (const void*)t.get()) : t->GetPath()) : std::string(); };
    const std::string key = Format("{}|{}|{}|{}|{}|{},{},{},{}|{},{},{}|{},{}|{}|{}|{}|{}|{}|{}|{}|{}", path(s.AlbedoMap), path(s.NormalMap),
                                   path(s.MetallicRoughnessMap), path(s.OcclusionMap), path(s.EmissiveMap), s.Albedo.x, s.Albedo.y,
                                   s.Albedo.z, s.Albedo.w, s.Emissive.x, s.Emissive.y, s.Emissive.z, s.Tiling.x, s.Tiling.y,
                                   s.Roughness, s.Metallic, s.NormalScale, s.AlphaCutoff, (int)s.Blend, s.DoubleSided, s.Unlit,
                                   s.CastShadows);
    if (auto it = m_Materials.find(key); it != m_Materials.end()) return it->second;
    auto m = CreateRef<Material>(s);
    m->Name = "Shared";
    m_Materials[key] = m;
    return m;
}

Ref<Material> AssetManager::GetSharedMaterial(const std::string& texture, float roughness, float metallic, const Vec3& emissive,
                                              const Vec2& tiling, bool unlit, bool castShadows, float alpha) {
    Material m;
    m.Albedo = {1, 1, 1, alpha};
    m.Roughness = roughness;
    m.Metallic = metallic;
    m.Emissive = emissive;
    m.Tiling = tiling;
    m.Unlit = unlit;
    m.CastShadows = castShadows;
    if (!texture.empty()) m.AlbedoMap = GetTexture(texture);
    return GetSharedMaterial(m);
}

std::optional<std::string> AssetManager::ReadText(const std::string& path) const {
    return FileSystem::ReadText(Resolve(path));
}

} // namespace Lapis
