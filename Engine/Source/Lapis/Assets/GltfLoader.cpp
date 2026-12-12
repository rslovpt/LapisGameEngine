#include "Lapis/Assets/GltfLoader.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <string_view>

#include "Lapis/Core/FileSystem.h"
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
    // Integers from untrusted files: anything that is not a finite number in
    // range yields `def` (a plain cast of an out-of-range double is UB).
    int Int(int def = -1) const { return T == Type::Number && N >= (double)INT_MIN && N <= (double)INT_MAX ? (int)N : def; }
    // A byte count / offset / element count: non-negative and below 2^53.
    // Returns false for anything else so callers can reject the file.
    bool ToSize(size_t& out, size_t def = 0) const {
        if (T == Type::Null) { out = def; return true; }
        if (T != Type::Number || !(N >= 0.0 && N <= 9007199254740992.0)) return false;
        out = (size_t)N;
        return true;
    }
};

int HexDigit(char h) {
    if (h >= '0' && h <= '9') return h - '0';
    if (h >= 'a' && h <= 'f') return h - 'a' + 10;
    if (h >= 'A' && h <= 'F') return h - 'A' + 10;
    return -1;
}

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
        while (p < e && n < sizeof(buf) - 1 && *p != '\0' && std::strchr("+-0123456789.eE", *p) != nullptr) buf[n++] = *p++;
        if (n == 0) return Fail("invalid JSON value");
        buf[n] = 0;
        v.T = Json::Type::Number;
        v.N = std::strtod(buf, nullptr);
        return true;
    }
    bool String(std::string& s) {
        ++p;   // opening quote
        while (p < e && *p != '"') {
            // Copy the run up to the next quote or escape in one go (data URIs
            // can be many megabytes long).
            const char* run = p;
            while (p < e && *p != '"' && *p != '\\') ++p;
            s.append(run, (size_t)(p - run));
            if (p >= e || *p == '"') break;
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
                        unsigned cp = 0;
                        for (int k = 1; k <= 4; ++k) {
                            const int d = HexDigit(p[k]);
                            if (d < 0) return Fail("bad \\u escape");
                            cp = cp * 16 + (unsigned)d;
                        }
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
                return Fail("unterminated JSON string");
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
u32 ReadU32(const unsigned char* d) { return (u32)d[0] | ((u32)d[1] << 8) | ((u32)d[2] << 16) | ((u32)d[3] << 24); }

std::string PercentDecode(const std::string& uri) {
    std::string decoded;
    decoded.reserve(uri.size());
    for (size_t k = 0; k < uri.size(); ++k) {
        const int hi = k + 2 < uri.size() && uri[k] == '%' ? HexDigit(uri[k + 1]) : -1;
        const int lo = hi >= 0 ? HexDigit(uri[k + 2]) : -1;
        if (lo >= 0) { decoded += (char)(hi * 16 + lo); k += 2; }
        else decoded += uri[k];
    }
    return decoded;
}

// Only files next to (or below) the model: no absolute paths, no URI schemes.
bool IsLocalRelative(const std::string& path) {
    return path.find("://") == std::string::npos && path.rfind("data:", 0) != 0 && !std::filesystem::path(path).has_root_path();
}

std::vector<unsigned char> DecodeBase64(std::string_view s) {
    std::vector<unsigned char> out;
    out.reserve(s.size() / 4 * 3 + 3);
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

// Output caps: a malformed or hostile file (one big mesh instanced by
// thousands of nodes) must not be able to exhaust memory.
constexpr size_t MaxVertices = size_t(1) << 24;   // 16M vertices (~600 MB)
constexpr size_t MaxIndices  = size_t(3) << 24;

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
bool MaterialInfo::SameSurface(const MaterialInfo& o) const {
    return Roughness == o.Roughness && Metallic == o.Metallic && Emissive.x == o.Emissive.x && Emissive.y == o.Emissive.y &&
           Emissive.z == o.Emissive.z && NormalScale == o.NormalScale && OcclusionStrength == o.OcclusionStrength &&
           AlphaCutoff == o.AlphaCutoff && Alpha == o.Alpha && DoubleSided == o.DoubleSided && Unlit == o.Unlit &&
           BaseColor == o.BaseColor && MetallicRoughness == o.MetallicRoughness && Normal == o.Normal &&
           Occlusion == o.Occlusion && EmissiveMap == o.EmissiveMap;
}

std::optional<Model> ParseModel(const std::vector<unsigned char>& data, const std::string& baseDir, Info* info) {
    Info local;
    Info& inf = info ? *info : local;
    auto fail = [&](const std::string& msg) -> std::optional<Model> { inf.Error = msg; return std::nullopt; };
    auto warn = [&](const std::string& msg) {
        if (std::find(inf.Warnings.begin(), inf.Warnings.end(), msg) == inf.Warnings.end()) inf.Warnings.push_back(msg);
    };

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
    if (doc["asset"]["version"].S.empty() || doc["asset"]["version"].S[0] != '2') return fail("only glTF 2.0 is supported");
    for (size_t i = 0; i < doc["extensionsRequired"].Size(); ++i) {
        const std::string& ext = doc["extensionsRequired"][i].S;
        if (ext == "KHR_draco_mesh_compression" || ext == "EXT_meshopt_compression")
            return fail(ext + " is not supported: export the model without mesh compression");
        if (ext != "KHR_materials_unlit" && ext != "KHR_materials_emissive_strength" && ext != "KHR_mesh_quantization" &&
            ext != "KHR_texture_transform")
            warn("required extension " + ext + " is not supported");
    }
    if (doc["skins"].Size() > 0 || doc["animations"].Size() > 0) warn("skins and animations are not imported yet (static pose)");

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
            bytes = DecodeBase64(std::string_view(uri).substr(comma + 1));
        } else {
            const std::string decoded = PercentDecode(uri);
            if (!IsLocalRelative(decoded)) return fail("unsupported buffer URI " + decoded);
            auto file = FileSystem::ReadBinary((std::filesystem::path(baseDir) / decoded).string());
            if (!file) return fail("cannot read buffer " + decoded);
            bytes = std::move(*file);
        }
        size_t need = 0;
        if (!b["byteLength"].ToSize(need)) return fail("buffer " + std::to_string(i) + " has an invalid byteLength");
        if (bytes.size() < need) return fail("buffer " + std::to_string(i) + " is too short");
        buffers.push_back(std::move(bytes));
    }

    // Resolves an accessor and proves that every element it describes lies
    // inside its buffer view and buffer. All arithmetic is overflow-checked:
    // the numbers come straight from the (untrusted) file.
    auto accessor = [&](int index, Accessor& out) -> bool {
        if (index < 0) return false;
        const Json& a = doc["accessors"][(size_t)index];
        if (a.T != Json::Type::Object || !a.Has("bufferView")) return false;   // sparse-only accessors not supported
        const int viewIndex = a["bufferView"].Int();
        if (viewIndex < 0) return false;
        const Json& view = doc["bufferViews"][(size_t)viewIndex];
        if (view.T != Json::Type::Object) return false;
        const int buffer = view["buffer"].Int();
        if (buffer < 0 || buffer >= (int)buffers.size()) return false;

        out.ComponentType = a["componentType"].Int(0);
        out.Components = ComponentCount(a["type"].S);
        out.Normalized = a["normalized"].B;
        size_t viewOffset = 0, viewLength = 0, accOffset = 0, stride = 0;
        if (!a["count"].ToSize(out.Count) || !view["byteOffset"].ToSize(viewOffset) || !view["byteLength"].ToSize(viewLength) ||
            !a["byteOffset"].ToSize(accOffset) || !view["byteStride"].ToSize(stride))
            return false;
        const size_t elem = (size_t)ComponentSize(out.ComponentType) * (size_t)out.Components;
        if (out.Count == 0 || elem == 0) return false;
        out.Stride = stride == 0 ? elem : stride;
        if (out.Stride < elem) return false;   // elements may not overlap

        const size_t bufferSize = buffers[(size_t)buffer].size();
        if (viewOffset > bufferSize || viewLength > bufferSize - viewOffset) return false;   // view inside the buffer
        if (accOffset > viewLength || elem > viewLength - accOffset) return false;           // first element inside the view
        const size_t room = viewLength - accOffset - elem;                                   // bytes after the first element
        if (out.Count - 1 > room / out.Stride) return false;                                 // last element inside the view
        out.Data = buffers[(size_t)buffer].data() + viewOffset + accOffset;
        return true;
    };

    Model model;

    // ---- images: embedded (buffer view / data URI) or files next to the model ----
    for (size_t i = 0; i < doc["images"].Size(); ++i) {
        const Json& im = doc["images"][i];
        ImageInfo image;
        image.Name = im["name"].S;
        const std::string& uri = im["uri"].S;
        if (uri.rfind("data:", 0) == 0) {
            const size_t comma = uri.find(',');
            if (comma != std::string::npos) image.Data = DecodeBase64(std::string_view(uri).substr(comma + 1));
        } else if (!uri.empty()) {
            const std::string decoded = PercentDecode(uri);
            if (IsLocalRelative(decoded)) image.Uri = decoded;
            else warn("image URI " + decoded + " is not a file next to the model");
        } else if (im.Has("bufferView")) {
            const Json& view = doc["bufferViews"][(size_t)std::max(im["bufferView"].Int(), 0)];
            const int buffer = view["buffer"].Int();
            size_t offset = 0, length = 0;
            if (im["bufferView"].Int() >= 0 && buffer >= 0 && buffer < (int)buffers.size() && view["byteOffset"].ToSize(offset) &&
                view["byteLength"].ToSize(length) && offset <= buffers[(size_t)buffer].size() &&
                length <= buffers[(size_t)buffer].size() - offset) {
                const unsigned char* b = buffers[(size_t)buffer].data() + offset;
                image.Data.assign(b, b + length);
            } else {
                warn("image " + std::to_string(i) + " has an invalid buffer view");
            }
        }
        model.Images.push_back(std::move(image));
    }
    inf.Images = model.Images.size();

    // ---- textures: image + sampler (wrap / filter) ----
    auto textureRef = [&](const Json& ti) {
        TextureRef ref;
        if (ti.T != Json::Type::Object) return ref;
        const int t = ti["index"].Int();
        if (t < 0 || t >= (int)doc["textures"].Size()) return ref;
        const Json& tex = doc["textures"][(size_t)t];
        const int image = tex["source"].Int();
        if (image < 0 || image >= (int)model.Images.size()) {   // e.g. KTX2 / WebP only (KHR_texture_basisu, EXT_texture_webp)
            warn("texture " + std::to_string(t) + " has no PNG / JPEG source");
            return ref;
        }
        ref.Image = image;
        if (ti["texCoord"].Int(0) != 0) warn("only the first UV set (TEXCOORD_0) is used");
        if (ti["extensions"].Has("KHR_texture_transform")) warn("KHR_texture_transform is ignored");
        const int sampler = tex["sampler"].Int();
        if (sampler >= 0 && sampler < (int)doc["samplers"].Size()) {
            const Json& smp = doc["samplers"][(size_t)sampler];
            const int wrap = smp["wrapS"].Int(10497);
            ref.Wrap = wrap == 33071 ? TextureWrap::Clamp : wrap == 33648 ? TextureWrap::Mirror : TextureWrap::Repeat;
            const int mag = smp["magFilter"].Int(9729), min = smp["minFilter"].Int(9987);
            if (mag == 9728) ref.Filter = TextureFilter::Nearest;                          // pixel art
            else if (min == 9728 || min == 9729) ref.Filter = TextureFilter::Linear;       // no mipmaps
        }
        return ref;
    };
    auto finite = [](double v, double lo, double hi, double def) { return v >= lo && v <= hi ? (float)v : (float)def; };   // NaN -> def

    // ---- materials ----
    struct Source { Vec4 Color{1.0f}; MaterialInfo Info; };
    std::vector<Source> sources;
    for (size_t i = 0; i < doc["materials"].Size(); ++i) {
        const Json& m = doc["materials"][i];
        const Json& pbr = m["pbrMetallicRoughness"];
        Source src;
        if (pbr["baseColorFactor"].Size() == 4)
            for (int c = 0; c < 4; ++c) src.Color[c] = finite(pbr["baseColorFactor"][(size_t)c].Num(1), 0.0, 1.0, 1.0);
        MaterialInfo& mi = src.Info;
        mi.Name = m["name"].S.empty() ? "Material " + std::to_string(i) : m["name"].S;
        mi.Roughness = finite(pbr["roughnessFactor"].Num(1.0), 0.0, 1.0, 1.0);
        mi.Metallic = finite(pbr["metallicFactor"].Num(1.0), 0.0, 1.0, 1.0);
        mi.BaseColor = textureRef(pbr["baseColorTexture"]);
        mi.MetallicRoughness = textureRef(pbr["metallicRoughnessTexture"]);
        mi.Normal = textureRef(m["normalTexture"]);
        mi.NormalScale = finite(m["normalTexture"]["scale"].Num(1.0), -16.0, 16.0, 1.0);
        mi.Occlusion = textureRef(m["occlusionTexture"]);
        mi.OcclusionStrength = finite(m["occlusionTexture"]["strength"].Num(1.0), 0.0, 1.0, 1.0);
        mi.EmissiveMap = textureRef(m["emissiveTexture"]);
        const float strength = finite(m["extensions"]["KHR_materials_emissive_strength"]["emissiveStrength"].Num(1.0), 0.0, 1e6, 1.0);
        if (m["emissiveFactor"].Size() == 3)
            for (int c = 0; c < 3; ++c) mi.Emissive[c] = finite(m["emissiveFactor"][(size_t)c].Num(0), 0.0, 1.0, 0.0) * strength;
        const std::string& mode = m["alphaMode"].S;
        mi.Alpha = mode == "MASK" ? AlphaMode::Masked : mode == "BLEND" ? AlphaMode::Translucent : AlphaMode::Opaque;
        mi.AlphaCutoff = finite(m["alphaCutoff"].Num(0.5), 0.0, 1.0, 0.5);
        mi.DoubleSided = m["doubleSided"].B;
        mi.Unlit = m["extensions"].Has("KHR_materials_unlit");
        sources.push_back(std::move(src));
    }
    inf.Materials = sources.size();

    // Material slots: glTF materials with the same surface (all but the base
    // color, which goes into the vertex colors) share one slot / SubMesh.
    std::vector<int> slotOf(sources.size(), -1);
    int defaultSlot = -1;
    auto addSlot = [&](const MaterialInfo& mi) {
        for (size_t k = 0; k < model.Materials.size(); ++k)
            if (model.Materials[k].SameSurface(mi)) return (int)k;
        model.Materials.push_back(mi);
        return (int)model.Materials.size() - 1;
    };
    auto slotFor = [&](int material) {
        if (material < 0 || material >= (int)sources.size()) {
            if (defaultSlot < 0) {   // primitives without a material: the engine's default surface
                MaterialInfo d;
                d.Name = "Default";
                d.Roughness = 0.5f;
                d.Metallic = 0.0f;
                defaultSlot = addSlot(d);
            }
            return defaultSlot;
        }
        if (slotOf[(size_t)material] < 0) slotOf[(size_t)material] = addSlot(sources[(size_t)material].Info);
        return slotOf[(size_t)material];
    };

    // ---- walk the scene graph ----
    MeshData& out = model.Mesh;
    std::vector<std::vector<u32>> slotIndices;
    std::vector<u8> needsNormal;   // per vertex: the primitive had no NORMAL attribute
    size_t totalIndices = 0;
    double roughSum = 0.0, metalSum = 0.0, weight = 0.0;
    bool anyNormalsMissing = false;
    auto emitMesh = [&](int meshIndex, const Mat4& world) -> bool {
        if (meshIndex < 0) return false;
        const Json& mesh = doc["meshes"][(size_t)meshIndex];
        const Vec3 c0 = world.TransformDirection({1, 0, 0}), c1 = world.TransformDirection({0, 1, 0}), c2 = world.TransformDirection({0, 0, 1});
        const float det = Dot(c0, Cross(c1, c2));
        const bool flip = det < 0.0f;   // mirrored nodes reverse winding
        // Normals use the inverse transpose; a degenerate (zero-scale) node
        // has none, so fall back to the matrix itself instead of NaNs.
        const Mat4 normalMat = std::abs(det) > 1e-12f ? Transpose(Inverse(world)) : world;
        for (size_t pi = 0; pi < mesh["primitives"].Size(); ++pi) {
            const Json& prim = mesh["primitives"][pi];
            if (prim["mode"].Int(4) != 4) continue;   // triangles only
            const Json& attrs = prim["attributes"];
            Accessor pos, nrm, uv, col, idx;
            if (!attrs.Has("POSITION") || !accessor(attrs["POSITION"].Int(), pos) || pos.Components != 3) return false;
            // Optional attributes are used only when their shape matches what is
            // read below (Get() reads components 0..n-1 of each element).
            const bool hasN = attrs.Has("NORMAL") && accessor(attrs["NORMAL"].Int(), nrm) && nrm.Count == pos.Count && nrm.Components == 3;
            const bool hasUV = attrs.Has("TEXCOORD_0") && accessor(attrs["TEXCOORD_0"].Int(), uv) && uv.Count == pos.Count && uv.Components == 2;
            const bool hasC = attrs.Has("COLOR_0") && accessor(attrs["COLOR_0"].Int(), col) && col.Count == pos.Count &&
                              (col.Components == 3 || col.Components == 4);
            const int materialIndex = prim.Has("material") ? prim["material"].Int() : -1;
            const int slot = slotFor(materialIndex);
            if ((size_t)slot >= slotIndices.size()) slotIndices.resize((size_t)slot + 1);
            const bool known = materialIndex >= 0 && materialIndex < (int)sources.size();
            const Vec4 color = known ? sources[(size_t)materialIndex].Color : Vec4(1.0f);
            const MaterialInfo& surface = model.Materials[(size_t)slot];
            // Linear base color -> sRGB (vertex colors are sRGB like Material::Albedo).
            Vec4 base = color;
            for (int c = 0; c < 3; ++c) base[c] = std::pow(std::max(base[c], 0.0f), 1.0f / 2.2f);

            const u32 first = (u32)out.Vertices.size();
            if (pos.Count > MaxVertices - out.Vertices.size()) return false;   // too big (see MaxVertices)
            out.Vertices.reserve(out.Vertices.size() + pos.Count);
            for (size_t v = 0; v < pos.Count; ++v) {
                Vertex vert;
                vert.Position = world.TransformPoint({pos.Get(v, 0), pos.Get(v, 1), pos.Get(v, 2)});
                vert.Normal = hasN ? Normalize(normalMat.TransformDirection({nrm.Get(v, 0), nrm.Get(v, 1), nrm.Get(v, 2)})) : Vec3(0, 1, 0);
                // glTF's UV origin is the image's top-left; Lapis images are stored bottom-up.
                vert.UV = hasUV ? Vec2(uv.Get(v, 0), 1.0f - uv.Get(v, 1)) : Vec2(0.0f);
                Vec4 c = base;
                if (hasC) {
                    Vec4 vc(col.Get(v, 0), col.Get(v, 1), col.Get(v, 2), col.Components == 4 ? col.Get(v, 3) : 1.0f);
                    for (int k = 0; k < 3; ++k) vc[k] = std::pow(std::max(vc[k], 0.0f), 1.0f / 2.2f);
                    c = c * vc;
                }
                vert.Color = PackColor(c);
                out.Vertices.push_back(vert);
            }
            needsNormal.resize(out.Vertices.size(), hasN ? 0 : 1);
            std::vector<u32>& dst = slotIndices[(size_t)slot];
            const size_t start = dst.size();
            if (prim.Has("indices")) {
                if (!accessor(prim["indices"].Int(), idx) || idx.Components != 1) return false;
                if (idx.Count > MaxIndices - totalIndices) return false;
                dst.reserve(dst.size() + idx.Count - idx.Count % 3);
                for (size_t k = 0; k + 2 < idx.Count; k += 3) {
                    u32 a = idx.Index(k), b = idx.Index(k + 1), c = idx.Index(k + 2);
                    if (a >= pos.Count || b >= pos.Count || c >= pos.Count) return false;
                    if (flip) std::swap(b, c);
                    dst.insert(dst.end(), {first + a, first + b, first + c});
                }
            } else {
                if (pos.Count > MaxIndices - totalIndices) return false;
                for (u32 k = 0; k + 2 < (u32)pos.Count; k += 3) {
                    if (flip) dst.insert(dst.end(), {first + k, first + k + 2, first + k + 1});
                    else dst.insert(dst.end(), {first + k, first + k + 1, first + k + 2});
                }
            }
            totalIndices += dst.size() - start;
            if (!hasN) anyNormalsMissing = true;
            const double w = (double)(dst.size() - start) + 1.0;
            roughSum += surface.Roughness * w;
            metalSum += surface.Metallic * w;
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

    // One index range per material slot.
    out.Indices.reserve(totalIndices);
    for (size_t slot = 0; slot < slotIndices.size(); ++slot) {
        if (slotIndices[slot].empty()) continue;
        out.SubMeshes.push_back({(u32)out.Indices.size(), (u32)slotIndices[slot].size(), (u32)slot});
        out.Indices.insert(out.Indices.end(), slotIndices[slot].begin(), slotIndices[slot].end());
    }
    if (out.Vertices.empty() || out.Indices.empty()) return fail("the file contains no triangle meshes");

    // Smooth normals only where the file had none (other primitives keep theirs).
    if (anyNormalsMissing) {
        std::vector<Vec3> sum(out.Vertices.size(), Vec3(0.0f));
        for (size_t i = 0; i + 2 < out.Indices.size(); i += 3) {
            const u32 a = out.Indices[i], b = out.Indices[i + 1], c = out.Indices[i + 2];
            if (!needsNormal[a] && !needsNormal[b] && !needsNormal[c]) continue;
            const Vec3 n = Cross(out.Vertices[b].Position - out.Vertices[a].Position, out.Vertices[c].Position - out.Vertices[a].Position);
            sum[a] += n; sum[b] += n; sum[c] += n;
        }
        for (size_t v = 0; v < out.Vertices.size(); ++v)
            if (needsNormal[v]) out.Vertices[v].Normal = LengthSq(sum[v]) > 0.0f ? Normalize(sum[v]) : Vec3(0, 1, 0);
    }
    if (weight > 0.0) { inf.Roughness = (float)(roughSum / weight); inf.Metallic = (float)(metalSum / weight); }
    return model;
}

std::optional<MeshData> Parse(const std::vector<unsigned char>& data, const std::string& baseDir, Info* info) {
    auto model = ParseModel(data, baseDir, info);
    if (!model) return std::nullopt;
    return std::move(model->Mesh);
}

std::optional<Model> LoadModel(const std::string& path, Info* info) {
    const auto data = FileSystem::ReadBinary(path);
    if (!data) {
        if (info) info->Error = "cannot open " + path;
        LAPIS_ERROR("glTF: cannot open {}", path);
        return std::nullopt;
    }
    Info local;
    Info& inf = info ? *info : local;
    auto model = ParseModel(*data, std::filesystem::path(path).parent_path().string(), &inf);
    if (!model) LAPIS_ERROR("glTF: {}: {}", path, inf.Error);
    for (const std::string& w : inf.Warnings) LAPIS_WARN("glTF: {}: {}", path, w);
    return model;
}

std::vector<std::string> ExternalFiles(const std::string& path) {
    std::vector<std::string> files;
    const auto data = FileSystem::ReadBinary(path);
    if (!data || data->empty() || (*data)[0] != '{') return files;
    Json doc;
    JsonParser parser((const char*)data->data(), (const char*)data->data() + data->size());
    if (!parser.Parse(doc)) return files;
    for (const char* list : {"buffers", "images"})
        for (size_t i = 0; i < doc[list].Size(); ++i) {
            const std::string& uri = doc[list][i]["uri"].S;
            if (uri.empty() || uri.rfind("data:", 0) == 0) continue;
            const std::string decoded = PercentDecode(uri);
            if (IsLocalRelative(decoded) && std::find(files.begin(), files.end(), decoded) == files.end()) files.push_back(decoded);
        }
    return files;
}

std::optional<MeshData> Load(const std::string& path, Info* info) {
    auto model = LoadModel(path, info);
    if (!model) return std::nullopt;
    return std::move(model->Mesh);
}

} // namespace Lapis::GltfLoader
