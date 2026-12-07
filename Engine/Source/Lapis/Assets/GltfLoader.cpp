#include "Lapis/Assets/GltfLoader.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>

#include "Lapis/Core/Log.h"

namespace Lapis::GltfLoader {

namespace {

// =============================================================================
// Minimal JSON (enough for glTF: objects, arrays, numbers, strings, bools)
// =============================================================================
struct Json {
    enum class Type { Null, Bool, Number, String, Array, Object } T = Type::Null;
    bool B = false;
    double N = 0.0;
    std::string S;
    std::vector<Json> A;
    std::map<std::string, Json> O;

    const Json& operator[](const std::string& key) const {
        static const Json null;
        if (T != Type::Object) return null;
        auto it = O.find(key);
        return it == O.end() ? null : it->second;
    }
    const Json& operator[](size_t i) const {
        static const Json null;
        return T == Type::Array && i < A.size() ? A[i] : null;
    }
    bool Has(const std::string& key) const { return T == Type::Object && O.count(key) > 0; }
    size_t Size() const { return T == Type::Array ? A.size() : 0; }
    double Num(double def = 0.0) const { return T == Type::Number ? N : def; }
    int Int(int def = -1) const { return T == Type::Number ? (int)N : def; }
};

class JsonParser {
public:
    JsonParser(const char* begin, const char* end) : p(begin), e(end) {}
    bool Parse(Json& out) { Skip(); if (!Value(out, 0)) return false; Skip(); return true; }
    std::string Error;

private:
    const char* p;
    const char* e;
    void Skip() { while (p < e && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) ++p; }
    bool Fail(const char* msg) { if (Error.empty()) Error = msg; return false; }
    bool Value(Json& v, int depth) {
        if (depth > 128) return Fail("JSON nested too deeply");
        Skip();
        if (p >= e) return Fail("unexpected end of JSON");
        const char c = *p;
        if (c == '{') return Object(v, depth);
        if (c == '[') return Array(v, depth);
        if (c == '"') { v.T = Json::Type::String; return String(v.S); }
        if (c == 't' && e - p >= 4 && !std::strncmp(p, "true", 4)) { v.T = Json::Type::Bool; v.B = true; p += 4; return true; }
        if (c == 'f' && e - p >= 5 && !std::strncmp(p, "false", 5)) { v.T = Json::Type::Bool; v.B = false; p += 5; return true; }
        if (c == 'n' && e - p >= 4 && !std::strncmp(p, "null", 4)) { v.T = Json::Type::Null; p += 4; return true; }
        return Number(v);
    }
    bool Number(Json& v) {
        char buf[64];
        size_t n = 0;
        while (p < e && n < sizeof(buf) - 1 && (std::strchr("+-0123456789.eE", *p) != nullptr)) buf[n++] = *p++;
        if (n == 0) return Fail("invalid JSON value");
        buf[n] = 0;
        v.T = Json::Type::Number;
        v.N = std::strtod(buf, nullptr);
        return true;
    }
    bool String(std::string& s) {
        ++p;   // opening quote
        while (p < e && *p != '"') {
            if (*p == '\\' && p + 1 < e) {
                ++p;
                switch (*p) {
                    case 'n': s += '\n'; break;
                    case 't': s += '\t'; break;
                    case 'r': s += '\r'; break;
                    case 'b': s += '\b'; break;
                    case 'f': s += '\f'; break;
                    case 'u': {
                        if (e - p < 5) return Fail("bad \\u escape");
                        const unsigned cp = (unsigned)std::strtoul(std::string(p + 1, 4).c_str(), nullptr, 16);
                        if (cp < 0x80) s += (char)cp;
                        else if (cp < 0x800) { s += (char)(0xC0 | (cp >> 6)); s += (char)(0x80 | (cp & 0x3F)); }
                        else { s += (char)(0xE0 | (cp >> 12)); s += (char)(0x80 | ((cp >> 6) & 0x3F)); s += (char)(0x80 | (cp & 0x3F)); }
                        p += 4;
                        break;
                    }
                    default: s += *p; break;
                }
                ++p;
            } else {
                s += *p++;
            }
        }
        if (p >= e) return Fail("unterminated JSON string");
        ++p;
        return true;
    }
    bool Array(Json& v, int depth) {
        v.T = Json::Type::Array;
        ++p;
        Skip();
        if (p < e && *p == ']') { ++p; return true; }
        while (p < e) {
            v.A.emplace_back();
            if (!Value(v.A.back(), depth + 1)) return false;
            Skip();
            if (p < e && *p == ',') { ++p; continue; }
            if (p < e && *p == ']') { ++p; return true; }
            return Fail("expected , or ] in JSON array");
        }
        return Fail("unterminated JSON array");
    }
    bool Object(Json& v, int depth) {
        v.T = Json::Type::Object;
        ++p;
        Skip();
        if (p < e && *p == '}') { ++p; return true; }
        while (p < e) {
            Skip();
            if (p >= e || *p != '"') return Fail("expected a key in JSON object");
            std::string key;
            if (!String(key)) return false;
            Skip();
            if (p >= e || *p != ':') return Fail("expected : in JSON object");
            ++p;
            if (!Value(v.O[key], depth + 1)) return false;
            Skip();
            if (p < e && *p == ',') { ++p; continue; }
            if (p < e && *p == '}') { ++p; return true; }
            return Fail("expected , or } in JSON object");
        }
        return Fail("unterminated JSON object");
    }
};

// =============================================================================
// helpers
// =============================================================================
bool ReadFile(const std::string& path, std::vector<unsigned char>& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    in.seekg(0, std::ios::end);
    const std::streamoff size = in.tellg();
    if (size < 0) return false;
    in.seekg(0, std::ios::beg);
    out.resize((size_t)size);
    return size == 0 || (bool)in.read(reinterpret_cast<char*>(out.data()), size);
}

u32 ReadU32(const unsigned char* d) { return (u32)d[0] | ((u32)d[1] << 8) | ((u32)d[2] << 16) | ((u32)d[3] << 24); }

std::vector<unsigned char> DecodeBase64(const std::string& s) {
    std::vector<unsigned char> out;
    u32 acc = 0;
    int bits = 0;
    for (char c : s) {
        int v;
        if (c >= 'A' && c <= 'Z') v = c - 'A';
        else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
        else if (c >= '0' && c <= '9') v = c - '0' + 52;
        else if (c == '+') v = 62;
        else if (c == '/') v = 63;
        else continue;
        acc = (acc << 6) | (u32)v;
        bits += 6;
        if (bits >= 8) { bits -= 8; out.push_back((unsigned char)((acc >> bits) & 0xFF)); }
    }
    return out;
}

Mat4 NodeMatrix(const Json& node) {
    const Json& m = node["matrix"];
    if (m.Size() == 16) {
        Mat4 r;
        for (int i = 0; i < 16; ++i) r.m[i] = (float)m[(size_t)i].Num();   // glTF matrices are column-major, like Mat4
        return r;
    }
    Vec3 t(0.0f), s(1.0f);
    Quat q = Quat::Identity();
    if (node["translation"].Size() == 3) t = {(float)node["translation"][0].Num(), (float)node["translation"][1].Num(), (float)node["translation"][2].Num()};
    if (node["scale"].Size() == 3) s = {(float)node["scale"][0].Num(1), (float)node["scale"][1].Num(1), (float)node["scale"][2].Num(1)};
    if (node["rotation"].Size() == 4) {
        q.x = (float)node["rotation"][0].Num();
        q.y = (float)node["rotation"][1].Num();
        q.z = (float)node["rotation"][2].Num();
        q.w = (float)node["rotation"][3].Num(1);
    }
    return ComposeTRS(t, q, s);
}

struct Accessor {
    const unsigned char* Data = nullptr;
    size_t Count = 0, Stride = 0;
    int Components = 0, ComponentType = 0;
    bool Normalized = false;

    float Get(size_t i, int c) const {
        const unsigned char* d = Data + i * Stride;
        switch (ComponentType) {
            case 5126: { float f; std::memcpy(&f, d + c * 4, 4); return f; }
            case 5121: { const float v = (float)d[c]; return Normalized ? v / 255.0f : v; }
            case 5120: { const float v = (float)(signed char)d[c]; return Normalized ? std::max(v / 127.0f, -1.0f) : v; }
            case 5123: { u16 v; std::memcpy(&v, d + c * 2, 2); return Normalized ? v / 65535.0f : (float)v; }
            case 5122: { i16 v; std::memcpy(&v, d + c * 2, 2); return Normalized ? std::max(v / 32767.0f, -1.0f) : (float)v; }
            case 5125: { u32 v; std::memcpy(&v, d + c * 4, 4); return (float)v; }
            default: return 0.0f;
        }
    }
    u32 Index(size_t i) const {
        const unsigned char* d = Data + i * Stride;
        if (ComponentType == 5125) { u32 v; std::memcpy(&v, d, 4); return v; }
        if (ComponentType == 5123) { u16 v; std::memcpy(&v, d, 2); return v; }
        if (ComponentType == 5121) return d[0];
        return 0;
    }
};

int ComponentCount(const std::string& type) {
    if (type == "SCALAR") return 1;
    if (type == "VEC2") return 2;
    if (type == "VEC3") return 3;
    if (type == "VEC4") return 4;
    if (type == "MAT4") return 16;
    return 0;
}
int ComponentSize(int type) { return type == 5126 || type == 5125 ? 4 : type == 5123 || type == 5122 ? 2 : 1; }

} // namespace

// =============================================================================
// loader
// =============================================================================
std::optional<MeshData> Parse(const std::vector<unsigned char>& data, const std::string& baseDir, Info* info) {
    Info local;
    Info& inf = info ? *info : local;
    auto fail = [&](const std::string& msg) -> std::optional<MeshData> { inf.Error = msg; return std::nullopt; };

    // ---- container ----
    const char* jsonBegin = nullptr;
    const char* jsonEnd = nullptr;
    std::vector<std::vector<unsigned char>> buffers;
    const unsigned char* glbBin = nullptr;
    size_t glbBinSize = 0;
    if (data.size() >= 12 && ReadU32(data.data()) == 0x46546C67u) {   // "glTF"
        const u32 total = std::min<u32>(ReadU32(&data[8]), (u32)data.size());
        size_t off = 12;
        while (off + 8 <= total) {
            const u32 len = ReadU32(&data[off]), type = ReadU32(&data[off + 4]);
            if (off + 8 + (size_t)len > total) return fail("truncated .glb chunk");
            if (type == 0x4E4F534Au) { jsonBegin = (const char*)&data[off + 8]; jsonEnd = jsonBegin + len; }    // JSON
            else if (type == 0x004E4942u) { glbBin = &data[off + 8]; glbBinSize = len; }                        // BIN
            off += 8 + ((len + 3) & ~3u);
        }
        if (!jsonBegin) return fail(".glb has no JSON chunk");
    } else {
        jsonBegin = (const char*)data.data();
        jsonEnd = jsonBegin + data.size();
    }

    Json doc;
    JsonParser parser(jsonBegin, jsonEnd);
    if (!parser.Parse(doc)) return fail("invalid glTF JSON: " + parser.Error);
    if (doc["asset"]["version"].S.rfind("2", 0) != 0) return fail("only glTF 2.0 is supported");

    // ---- buffers ----
    for (size_t i = 0; i < doc["buffers"].Size(); ++i) {
        const Json& b = doc["buffers"][i];
        const std::string& uri = b["uri"].S;
        std::vector<unsigned char> bytes;
        if (uri.empty()) {
            if (!glbBin) return fail("buffer " + std::to_string(i) + " has no data");
            bytes.assign(glbBin, glbBin + glbBinSize);
        } else if (uri.rfind("data:", 0) == 0) {
            const size_t comma = uri.find(',');
            if (comma == std::string::npos) return fail("bad data URI");
            bytes = DecodeBase64(uri.substr(comma + 1));
        } else {
            std::string file = uri;
            // %20 etc. in URIs
            std::string decoded;
            for (size_t k = 0; k < file.size(); ++k) {
                if (file[k] == '%' && k + 2 < file.size()) { decoded += (char)std::strtol(file.substr(k + 1, 2).c_str(), nullptr, 16); k += 2; }
                else decoded += file[k];
            }
            if (!ReadFile((std::filesystem::path(baseDir) / decoded).string(), bytes)) return fail("cannot read buffer " + decoded);
        }
        const size_t need = (size_t)b["byteLength"].Num(0);
        if (bytes.size() < need) return fail("buffer " + std::to_string(i) + " is too short");
        buffers.push_back(std::move(bytes));
    }

    auto accessor = [&](int index, Accessor& out) -> bool {
        const Json& a = doc["accessors"][(size_t)index];
        if (a.T != Json::Type::Object) return false;
        out.Count = (size_t)a["count"].Num(0);
        out.ComponentType = a["componentType"].Int(0);
        out.Components = ComponentCount(a["type"].S);
        out.Normalized = a["normalized"].B;
        if (!a.Has("bufferView")) return false;   // sparse-only accessors not supported
        const Json& view = doc["bufferViews"][(size_t)a["bufferView"].Int(0)];
        const int buffer = view["buffer"].Int(0);
        if (buffer < 0 || buffer >= (int)buffers.size()) return false;
        const size_t elem = (size_t)ComponentSize(out.ComponentType) * (size_t)out.Components;
        out.Stride = view.Has("byteStride") ? (size_t)view["byteStride"].Num(0) : elem;
        const size_t offset = (size_t)view["byteOffset"].Num(0) + (size_t)a["byteOffset"].Num(0);
        const size_t viewEnd = (size_t)view["byteOffset"].Num(0) + (size_t)view["byteLength"].Num(0);
        if (out.Count == 0 || elem == 0) return false;
        if (offset + (out.Count - 1) * out.Stride + elem > std::min(viewEnd, buffers[buffer].size())) return false;
        out.Data = buffers[buffer].data() + offset;
        return true;
    };

    // ---- materials: base color factor (+ roughness / metallic averages) ----
    struct Mat { Vec4 Color{1.0f}; float Roughness = 1.0f, Metallic = 1.0f; };
    std::vector<Mat> materials;
    for (size_t i = 0; i < doc["materials"].Size(); ++i) {
        const Json& m = doc["materials"][i];
        const Json& pbr = m["pbrMetallicRoughness"];
        Mat mat;
        if (pbr["baseColorFactor"].Size() == 4)
            for (int c = 0; c < 4; ++c) mat.Color[c] = (float)pbr["baseColorFactor"][(size_t)c].Num(1);
        mat.Roughness = (float)pbr["roughnessFactor"].Num(1.0);
        mat.Metallic = (float)pbr["metallicFactor"].Num(1.0);
        materials.push_back(mat);
    }
    inf.Materials = materials.size();

    // ---- walk the scene graph ----
    MeshData out;
    double roughSum = 0.0, metalSum = 0.0, weight = 0.0;
    bool anyNormalsMissing = false;
    auto emitMesh = [&](int meshIndex, const Mat4& world) -> bool {
        const Json& mesh = doc["meshes"][(size_t)meshIndex];
        const Mat4 normalMat = Transpose(Inverse(world));
        const Vec3 c0 = world.TransformDirection({1, 0, 0}), c1 = world.TransformDirection({0, 1, 0}), c2 = world.TransformDirection({0, 0, 1});
        const bool flip = Dot(c0, Cross(c1, c2)) < 0.0f;   // mirrored nodes reverse winding
        for (size_t pi = 0; pi < mesh["primitives"].Size(); ++pi) {
            const Json& prim = mesh["primitives"][pi];
            if (prim["mode"].Int(4) != 4) continue;   // triangles only
            const Json& attrs = prim["attributes"];
            Accessor pos, nrm, uv, col, idx;
            if (!attrs.Has("POSITION") || !accessor(attrs["POSITION"].Int(), pos) || pos.Components != 3) return false;
            const bool hasN = attrs.Has("NORMAL") && accessor(attrs["NORMAL"].Int(), nrm) && nrm.Count == pos.Count;
            const bool hasUV = attrs.Has("TEXCOORD_0") && accessor(attrs["TEXCOORD_0"].Int(), uv) && uv.Count == pos.Count;
            const bool hasC = attrs.Has("COLOR_0") && accessor(attrs["COLOR_0"].Int(), col) && col.Count == pos.Count;
            Mat material;
            if (prim.Has("material") && prim["material"].Int() >= 0 && prim["material"].Int() < (int)materials.size())
                material = materials[(size_t)prim["material"].Int()];
            // Linear base color -> sRGB (vertex colors are sRGB like Material::Albedo).
            Vec4 base = material.Color;
            for (int c = 0; c < 3; ++c) base[c] = std::pow(std::max(base[c], 0.0f), 1.0f / 2.2f);

            const u32 first = (u32)out.Vertices.size();
            if (out.Vertices.size() + pos.Count > 0xFFFFFFF0u) return false;
            for (size_t v = 0; v < pos.Count; ++v) {
                Vertex vert;
                vert.Position = world.TransformPoint({pos.Get(v, 0), pos.Get(v, 1), pos.Get(v, 2)});
                vert.Normal = hasN ? Normalize(normalMat.TransformDirection({nrm.Get(v, 0), nrm.Get(v, 1), nrm.Get(v, 2)})) : Vec3(0, 1, 0);
                vert.UV = hasUV ? Vec2(uv.Get(v, 0), uv.Get(v, 1)) : Vec2(0.0f);
                Vec4 c = base;
                if (hasC) {
                    Vec4 vc(col.Get(v, 0), col.Get(v, 1), col.Get(v, 2), col.Components == 4 ? col.Get(v, 3) : 1.0f);
                    for (int k = 0; k < 3; ++k) vc[k] = std::pow(std::max(vc[k], 0.0f), 1.0f / 2.2f);
                    c = c * vc;
                }
                vert.Color = PackColor(c);
                out.Vertices.push_back(vert);
            }
            const size_t start = out.Indices.size();
            if (prim.Has("indices")) {
                if (!accessor(prim["indices"].Int(), idx)) return false;
                for (size_t k = 0; k + 2 < idx.Count; k += 3) {
                    u32 a = idx.Index(k), b = idx.Index(k + 1), c = idx.Index(k + 2);
                    if (a >= pos.Count || b >= pos.Count || c >= pos.Count) return false;
                    if (flip) std::swap(b, c);
                    out.Indices.insert(out.Indices.end(), {first + a, first + b, first + c});
                }
            } else {
                for (u32 k = 0; k + 2 < (u32)pos.Count; k += 3) {
                    if (flip) out.Indices.insert(out.Indices.end(), {first + k, first + k + 2, first + k + 1});
                    else out.Indices.insert(out.Indices.end(), {first + k, first + k + 1, first + k + 2});
                }
            }
            if (!hasN) anyNormalsMissing = true;
            const double w = (double)(out.Indices.size() - start) + 1.0;
            roughSum += material.Roughness * w;
            metalSum += material.Metallic * w;
            weight += w;
            ++inf.Primitives;
        }
        return true;
    };

    std::vector<int> roots;
    const int sceneIndex = doc["scene"].Int(0);
    if (doc["scenes"].Size() > 0) {
        const Json& scene = doc["scenes"][(size_t)std::max(sceneIndex, 0)];
        for (size_t i = 0; i < scene["nodes"].Size(); ++i) roots.push_back(scene["nodes"][i].Int());
    } else {
        for (size_t i = 0; i < doc["nodes"].Size(); ++i) roots.push_back((int)i);
    }
    // Iterative DFS with a depth limit (malformed files may have cycles).
    struct Item { int Node; Mat4 Parent; int Depth; };
    std::vector<Item> stack;
    for (auto it = roots.rbegin(); it != roots.rend(); ++it) stack.push_back({*it, Mat4::Identity(), 0});
    size_t visited = 0;
    while (!stack.empty()) {
        const Item item = stack.back();
        stack.pop_back();
        if (item.Node < 0 || item.Node >= (int)doc["nodes"].Size() || item.Depth > 64 || ++visited > 100000) continue;
        const Json& node = doc["nodes"][(size_t)item.Node];
        const Mat4 world = item.Parent * NodeMatrix(node);
        ++inf.Nodes;
        if (node.Has("mesh") && !emitMesh(node["mesh"].Int(), world)) return fail("bad mesh data in node " + std::to_string(item.Node));
        for (size_t i = node["children"].Size(); i-- > 0;) stack.push_back({node["children"][i].Int(), world, item.Depth + 1});
    }
    // No scene graph at all: emit every mesh untransformed.
    if (inf.Nodes == 0)
        for (size_t m = 0; m < doc["meshes"].Size(); ++m)
            if (!emitMesh((int)m, Mat4::Identity())) return fail("bad mesh data");

    if (out.Vertices.empty() || out.Indices.empty()) return fail("the file contains no triangle meshes");
    if (anyNormalsMissing) out.RecalculateNormals();
    if (weight > 0.0) { inf.Roughness = (float)(roughSum / weight); inf.Metallic = (float)(metalSum / weight); }
    return out;
}

std::optional<MeshData> Load(const std::string& path, Info* info) {
    std::vector<unsigned char> data;
    if (!ReadFile(path, data)) {
        if (info) info->Error = "cannot open " + path;
        return std::nullopt;
    }
    Info local;
    auto mesh = Parse(data, std::filesystem::path(path).parent_path().string(), info ? info : &local);
    if (!mesh) LAPIS_ERROR("glTF: {}: {}", path, (info ? info : &local)->Error);
    return mesh;
}

} // namespace Lapis::GltfLoader
