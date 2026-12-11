#include "Lapis/Assets/ObjLoader.h"

#include <cmath>
#include <filesystem>
#include <vector>

#include "Lapis/Core/FileSystem.h"
#include "Lapis/Core/Log.h"
#include "Lapis/Core/Parse.h"

namespace Lapis::ObjLoader {

namespace {

// One output vertex per distinct (position, uv, normal, material) corner.
struct Key {
    int V, T, N, M;
    bool operator==(const Key& o) const { return V == o.V && T == o.T && N == o.N && M == o.M; }
};
struct KeyHash {
    size_t operator()(const Key& k) const noexcept {
        u64 h = (u64)(u32)k.V * 0x9E3779B97F4A7C15ull;
        h ^= ((u64)(u32)k.T + 0x632BE59BD9B4E019ull) * 0xBF58476D1CE4E5B9ull;
        h ^= ((u64)(u32)k.N + 0x94D049BB133111EBull) * 0x94D049BB133111EBull;
        h ^= (u64)(u32)k.M * 0xD6E8FEB86659FD93ull;
        return (size_t)(h ^ (h >> 31));
    }
};

// A 1-based (or negative, relative) OBJ index -> 0-based. -1 when the part is
// absent, -2 when it is malformed or out of range.
int ResolveIndex(std::string_view part, size_t count) {
    if (part.empty()) return -1;
    int i = 0;
    if (!ParseNumber(part, i)) return -2;
    if (i > 0) return (size_t)i - 1 < count ? i - 1 : -2;
    if (i < 0) return (long long)count + i >= 0 ? (int)((long long)count + i) : -2;
    return -2;
}

// Linear color (as Blender writes Kd) -> sRGB, matching vertex colors.
float ToSRGB(float v) { return std::pow(std::max(v, 0.0f), 1.0f / 2.2f); }

} // namespace

MaterialColors ParseMtl(std::string_view text) {
    MaterialColors out;
    Vec4* current = nullptr;
    ForEachLine(text, [&](std::string_view line, int) {
        const std::string_view tag = NextToken(line);
        if (tag == "newmtl") {
            current = &out.insert_or_assign(std::string(Trim(line)), Vec4(1.0f)).first->second;
        } else if (current && tag == "Kd") {
            float rgb[3] = {1.0f, 1.0f, 1.0f};
            for (float& c : rgb) ParseNumber(NextToken(line), c);
            current->x = ToSRGB(rgb[0]);
            current->y = ToSRGB(rgb[1]);
            current->z = ToSRGB(rgb[2]);
        } else if (current && tag == "d") {
            ParseNumber(NextToken(line), current->w);
        } else if (current && tag == "Tr") {   // transparency = 1 - d
            float tr = 0.0f;
            if (ParseNumber(NextToken(line), tr)) current->w = 1.0f - tr;
        }
        return true;
    });
    return out;
}

std::optional<MeshData> Parse(std::string_view text, const MaterialColors* materials) {
    std::vector<Vec3> positions, normals;
    std::vector<Vec4> colors;         // per position (only when the file has `v x y z r g b`)
    std::vector<Vec2> uvs;
    std::vector<Vec4> palette;        // material colors used so far (Key::M indexes it)
    std::vector<std::string_view> paletteNames;
    std::vector<u32> face;            // reused for every face
    std::unordered_map<Key, u32, KeyHash> lookup;
    MeshData mesh;
    bool missingNormals = false;
    int material = -1;

    const bool ok = ForEachLine(text, [&](std::string_view line, int lineNo) {
        const std::string_view tag = NextToken(line);
        if (tag.empty() || tag.front() == '#') return true;

        if (tag == "v") {
            // x y z [w] or x y z r g b
            float f[7];
            int n = 0;
            for (std::string_view tok = NextToken(line); !tok.empty() && n < 7; tok = NextToken(line)) {
                if (!ParseNumber(tok, f[n])) { LAPIS_ERROR("OBJ: bad number on line {}", lineNo); return false; }
                ++n;
            }
            if (n < 3) { LAPIS_ERROR("OBJ: vertex with fewer than 3 coordinates on line {}", lineNo); return false; }
            positions.push_back({f[0], f[1], f[2]});
            if (n >= 6) {
                if (colors.empty()) colors.resize(positions.size() - 1, Vec4(1.0f));
                colors.push_back({f[n - 3], f[n - 2], f[n - 1], 1.0f});
            } else if (!colors.empty()) {
                colors.push_back(Vec4(1.0f));
            }
        } else if (tag == "vt") {
            Vec2 t(0.0f);
            ParseNumber(NextToken(line), t.x);
            ParseNumber(NextToken(line), t.y);
            uvs.push_back(t);
        } else if (tag == "vn") {
            Vec3 n(0.0f);
            ParseNumber(NextToken(line), n.x);
            ParseNumber(NextToken(line), n.y);
            ParseNumber(NextToken(line), n.z);
            normals.push_back(Normalize(n));
        } else if (tag == "usemtl") {
            material = -1;
            const std::string_view name = Trim(line);
            if (materials) {
                if (auto it = materials->find(std::string(name)); it != materials->end()) {
                    // Reuse the palette slot of a material that was used before.
                    for (size_t i = 0; i < paletteNames.size() && material < 0; ++i)
                        if (paletteNames[i] == name) material = (int)i;
                    if (material < 0) {
                        material = (int)palette.size();
                        palette.push_back(it->second);
                        paletteNames.push_back(it->first);   // view into the map's key (stable)
                    }
                }
            }
        } else if (tag == "f") {
            face.clear();
            for (std::string_view vert = NextToken(line); !vert.empty(); vert = NextToken(line)) {
                // v, v/t, v//n or v/t/n
                std::string_view parts[3];
                for (int k = 0; k < 3; ++k) {
                    const size_t slash = vert.find('/');
                    parts[k] = vert.substr(0, slash);
                    if (slash == std::string_view::npos) break;
                    vert.remove_prefix(slash + 1);
                }
                const Key key{ResolveIndex(parts[0], positions.size()), ResolveIndex(parts[1], uvs.size()),
                              ResolveIndex(parts[2], normals.size()), material};
                if (key.V < 0 || key.T == -2 || key.N == -2) {
                    LAPIS_ERROR("OBJ: bad index on line {}", lineNo);
                    return false;
                }
                auto [it, inserted] = lookup.try_emplace(key, (u32)mesh.Vertices.size());
                if (inserted) {
                    Vertex v;
                    v.Position = positions[(size_t)key.V];
                    v.UV = key.T >= 0 ? uvs[(size_t)key.T] : Vec2(0.0f);
                    if (key.N >= 0) v.Normal = normals[(size_t)key.N];
                    else missingNormals = true;
                    Vec4 color(1.0f);
                    if (!colors.empty()) color = colors[(size_t)key.V];
                    if (key.M >= 0) color = color * palette[(size_t)key.M];
                    v.Color = PackColor(color);
                    mesh.Vertices.push_back(v);
                }
                face.push_back(it->second);
            }
            for (size_t k = 1; k + 1 < face.size(); ++k) {
                mesh.Indices.push_back(face[0]);
                mesh.Indices.push_back(face[k]);
                mesh.Indices.push_back(face[k + 1]);
            }
        }
        // o, g, s, mtllib (handled by Load), l, p: ignored
        return true;
    });

    if (!ok || mesh.Indices.empty()) return std::nullopt;
    if (missingNormals) mesh.RecalculateNormals();
    return mesh;
}

std::optional<MeshData> Load(const std::string& path) {
    const auto text = FileSystem::ReadText(path);
    if (!text) { LAPIS_ERROR("OBJ: cannot read '{}'", path); return std::nullopt; }

    // Material libraries are resolved relative to the OBJ file.
    MaterialColors materials;
    const std::filesystem::path dir = std::filesystem::path(path).parent_path();
    ForEachLine(*text, [&](std::string_view line, int) {
        if (NextToken(line) != "mtllib") return true;
        const std::string_view file = Trim(line);
        if (file.empty() || std::filesystem::path(file).has_root_path()) return true;   // only files next to the model
        if (const auto mtl = FileSystem::ReadText((dir / std::filesystem::path(file)).string())) {
            MaterialColors lib = ParseMtl(*mtl);
            materials.merge(lib);
        } else {
            LAPIS_WARN("OBJ: material library '{}' not found next to '{}'", file, path);
        }
        return true;
    });

    auto mesh = Parse(*text, materials.empty() ? nullptr : &materials);
    if (!mesh) LAPIS_ERROR("OBJ: failed to load '{}'", path);
    return mesh;
}

} // namespace Lapis::ObjLoader
