#include "TestFramework.h"

#include <cmath>
#include <cstring>
#include <filesystem>

#include "Lapis/Assets/GltfLoader.h"
#include "Lapis/Assets/ImageLoader.h"
#include "Lapis/Assets/ObjLoader.h"
#include "Lapis/Core/FileSystem.h"
#include "Lapis/Renderer/Mesh.h"

using namespace Lapis;

LAPIS_TEST(Assets, ObjQuadWithNormals) {
    const char* obj =
        "# quad\n"
        "v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\n"
        "vt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\n"
        "vn 0 0 1\n"
        "f 1/1/1 2/2/1 3/3/1 4/4/1\n";
    auto mesh = ObjLoader::Parse(obj);
    CHECK(mesh.has_value());
    if (!mesh) return;
    CHECK(mesh->Vertices.size() == 4);
    CHECK(mesh->Indices.size() == 6);
    CHECK(NearlyEqual(mesh->Vertices[2].Normal, Vec3(0, 0, 1)));
}

LAPIS_TEST(Assets, ObjNegativeIndicesAndGeneratedNormals) {
    const char* obj = "v 0 0 0\nv 1 0 0\nv 0 0 -1\nf -3 -2 -1\n";
    auto mesh = ObjLoader::Parse(obj);
    CHECK(mesh.has_value());
    if (!mesh) return;
    CHECK(mesh->Indices.size() == 3);
    CHECK(NearlyEqual(mesh->Vertices[0].Normal, Vec3(0, 1, 0)));
}

LAPIS_TEST(Assets, ObjRejectsGarbage) {
    CHECK(!ObjLoader::Parse("f 1 2 3\n").has_value());
    CHECK(!ObjLoader::Parse("").has_value());
}

LAPIS_TEST(Assets, ObjMaterialColors) {
    const ObjLoader::MaterialColors mtl = ObjLoader::ParseMtl("newmtl Red\nKd 1 0 0\nnewmtl Half\nKd 1 1 1\nd 0.5\n");
    CHECK(mtl.size() == 2);
    const char* obj =
        "mtllib x.mtl\n"
        "v 0 0 0\nv 1 0 0\nv 0 1 0\nv 1 1 0\n"
        "usemtl Red\nf 1 2 3\n"
        "usemtl Half\nf 2 4 3\n";
    auto mesh = ObjLoader::Parse(obj, &mtl);
    REQUIRE(mesh.has_value());
    // Corners 2 and 3 are shared by both faces but with different materials,
    // so they are split: 3 + 3 vertices.
    CHECK(mesh->Vertices.size() == 6);
    CHECK(mesh->Vertices[0].Color == PackColor({1, 0, 0, 1}));
    CHECK(mesh->Vertices[3].Color == PackColor({1, 1, 1, 0.5f}));
    // Unknown materials and files without a library keep white.
    auto plain = ObjLoader::Parse("v 0 0 0\nv 1 0 0\nv 0 1 0\nusemtl Nope\nf 1 2 3\n");
    REQUIRE(plain.has_value());
    CHECK(plain->Vertices[0].Color == 0xFFFFFFFFu);
}

LAPIS_TEST(Assets, ObjVertexColorsAndBadNumbers) {
    auto mesh = ObjLoader::Parse("v 0 0 0 1 0 0\nv 1 0 0 0 1 0\nv 0 1 0 0 0 1\nf 1 2 3\n");
    REQUIRE(mesh.has_value());
    CHECK(mesh->Vertices[1].Color == PackColor({0, 1, 0, 1}));
    CHECK(!ObjLoader::Parse("v 0 zero 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n").has_value());
    CHECK(!ObjLoader::Parse("v 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n").has_value());
    CHECK(!ObjLoader::Parse("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 4\n").has_value());
}

LAPIS_TEST(Assets, BmpRoundTrip) {
    std::vector<u8> rgba(3 * 2 * 4);
    for (size_t i = 0; i < rgba.size(); ++i) rgba[i] = u8(i * 10);
    for (size_t i = 3; i < rgba.size(); i += 4) rgba[i] = 255; // BMP 24-bit drops alpha
    auto bytes = ImageLoader::EncodeBMP(3, 2, rgba);
    auto img = ImageLoader::LoadBMP(bytes);
    CHECK(img.has_value());
    if (img) {
        CHECK(img->Width == 3 && img->Height == 2);
        CHECK(img->Pixels == rgba);
    }
}

LAPIS_TEST(Assets, TgaUncompressedAndRLE) {
    // 2x1 32-bit uncompressed, bottom-up: pixel0 = red, pixel1 = green (BGRA in file)
    std::vector<u8> raw = {0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 0, 1, 0, 32, 8,
                           0, 0, 255, 255,   0, 255, 0, 128};
    auto a = ImageLoader::LoadTGA(raw);
    CHECK(a.has_value());
    if (a) {
        CHECK(a->Pixels[0] == 255 && a->Pixels[1] == 0 && a->Pixels[3] == 255);
        CHECK(a->Pixels[5] == 255 && a->Pixels[7] == 128);
    }
    // 3x1 24-bit RLE: one run packet of 3 blue pixels
    std::vector<u8> rle = {0, 0, 10, 0, 0, 0, 0, 0, 0, 0, 0, 0, 3, 0, 1, 0, 24, 0,
                           0x82, 255, 0, 0};
    auto b = ImageLoader::LoadTGA(rle);
    CHECK(b.has_value());
    if (b) for (int i = 0; i < 3; ++i) CHECK(b->Pixels[i * 4 + 2] == 255 && b->Pixels[i * 4] == 0);
    CHECK(!ImageLoader::LoadTGA({1, 2, 3}).has_value());
}

LAPIS_TEST(Assets, PrimitiveWindingMatchesNormals) {
    // Every triangle's geometric normal must agree with its vertex normals
    // (counter-clockwise front faces), otherwise back-face culling breaks.
    for (const MeshData& m : {MeshFactory::Cube(), MeshFactory::Plane(2, 3), MeshFactory::Sphere(1, 12, 8)}) {
        int bad = 0;
        for (size_t i = 0; i + 2 < m.Indices.size(); i += 3) {
            const Vertex& a = m.Vertices[m.Indices[i]];
            const Vertex& b = m.Vertices[m.Indices[i + 1]];
            const Vertex& c = m.Vertices[m.Indices[i + 2]];
            const Vec3 n = Cross(b.Position - a.Position, c.Position - a.Position);
            if (LengthSq(n) < 1e-10f) continue; // degenerate pole triangles
            if (Dot(n, a.Normal + b.Normal + c.Normal) <= 0.0f) ++bad;
        }
        CHECK(bad == 0);
    }
}

// ---- glTF ------------------------------------------------------------------
namespace {
// One red triangle at (0,0,0) (1,0,0) (0,1,0), indexed with u16, in a node
// translated by (1,2,3). `json` may be edited by tests to break things.
const char* kTriangleJson =
    R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],)"
    R"("nodes":[{"mesh":0,"translation":[1,2,3]}],)"
    R"("meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1,"material":0}]}],)"
    R"("materials":[{"pbrMetallicRoughness":{"baseColorFactor":[1,0,0,1],"roughnessFactor":0.25,"metallicFactor":0}}],)"
    R"("buffers":[{"byteLength":44}],)"
    R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":6}],)"
    R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},)"
    R"({"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}]})";

std::vector<unsigned char> TriangleBin() {
    std::vector<unsigned char> bin(44, 0);
    const float pos[9] = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    const unsigned short idx[3] = {0, 1, 2};
    std::memcpy(bin.data(), pos, sizeof(pos));
    std::memcpy(bin.data() + 36, idx, sizeof(idx));
    return bin;
}

void PutU32(std::vector<unsigned char>& out, unsigned v) {
    for (int i = 0; i < 4; ++i) out.push_back((unsigned char)(v >> (8 * i)));
}

std::vector<unsigned char> MakeGlb(std::string json, const std::vector<unsigned char>& bin) {
    while (json.size() % 4) json += ' ';
    std::vector<unsigned char> out;
    PutU32(out, 0x46546C67u);   // "glTF"
    PutU32(out, 2);
    PutU32(out, (unsigned)(12 + 8 + json.size() + 8 + bin.size()));
    PutU32(out, (unsigned)json.size());
    PutU32(out, 0x4E4F534Au);   // JSON
    out.insert(out.end(), json.begin(), json.end());
    PutU32(out, (unsigned)bin.size());
    PutU32(out, 0x004E4942u);   // BIN
    out.insert(out.end(), bin.begin(), bin.end());
    return out;
}

std::string Base64(const std::vector<unsigned char>& data) {
    static const char* abc = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (size_t i = 0; i < data.size(); i += 3) {
        const unsigned n = (unsigned)data[i] << 16 | (i + 1 < data.size() ? (unsigned)data[i + 1] << 8 : 0) | (i + 2 < data.size() ? data[i + 2] : 0);
        out += abc[(n >> 18) & 63];
        out += abc[(n >> 12) & 63];
        out += i + 1 < data.size() ? abc[(n >> 6) & 63] : '=';
        out += i + 2 < data.size() ? abc[n & 63] : '=';
    }
    return out;
}

std::string Replace(std::string s, const std::string& from, const std::string& to) {
    const size_t at = s.find(from);
    if (at != std::string::npos) s.replace(at, from.size(), to);
    return s;
}
} // namespace

LAPIS_TEST(Assets, GlbTriangle) {
    GltfLoader::Info info;
    auto mesh = GltfLoader::Parse(MakeGlb(kTriangleJson, TriangleBin()), "", &info);
    REQUIRE(mesh.has_value());
    REQUIRE(mesh->Vertices.size() == 3);
    REQUIRE(mesh->Indices.size() == 3);
    CHECK(NearlyEqual(mesh->Vertices[0].Position, Vec3(1, 2, 3)));   // node translation applied
    CHECK(NearlyEqual(mesh->Vertices[1].Position, Vec3(2, 2, 3)));
    CHECK(NearlyEqual(mesh->Vertices[2].Position, Vec3(1, 3, 3)));
    CHECK(mesh->Indices[0] == 0 && mesh->Indices[1] == 1 && mesh->Indices[2] == 2);
    CHECK(NearlyEqual(mesh->Vertices[0].Normal, Vec3(0, 0, 1)));       // generated (no NORMAL attribute)
    CHECK(mesh->Vertices[0].Color == PackColor({1, 0, 0, 1}));    // material base color baked in
    CHECK(info.Primitives == 1 && info.Materials == 1 && info.Nodes == 1);
    CHECK(std::abs(info.Roughness - 0.25f) < 1e-4f && std::abs(info.Metallic) < 1e-4f);
}

LAPIS_TEST(Assets, GltfDataUri) {
    const std::string json = Replace(kTriangleJson, R"("buffers":[{"byteLength":44}])",
                                     R"("buffers":[{"byteLength":44,"uri":"data:application/octet-stream;base64,)" + Base64(TriangleBin()) + R"("}])");
    const std::vector<unsigned char> bytes(json.begin(), json.end());
    auto mesh = GltfLoader::Parse(bytes, "", nullptr);
    REQUIRE(mesh.has_value());
    CHECK(mesh->Vertices.size() == 3 && mesh->Indices.size() == 3);
}

LAPIS_TEST(Assets, GltfMirroredNodeKeepsFrontFaces) {
    const std::string json = Replace(kTriangleJson, R"("translation":[1,2,3])", R"("scale":[-1,1,1])");
    auto mesh = GltfLoader::Parse(MakeGlb(json, TriangleBin()), "", nullptr);
    REQUIRE(mesh.has_value());
    // Mirroring flips the winding; the loader swaps it back so the face still
    // points along +Z (its normal is generated from the winding).
    CHECK(NearlyEqual(mesh->Vertices[0].Normal, Vec3(0, 0, 1)));
}

LAPIS_TEST(Assets, GltfRejectsMalformedFiles) {
    const std::vector<unsigned char> bin = TriangleBin();
    auto bad = [&](const std::string& from, const std::string& to) {
        GltfLoader::Info info;
        const bool loaded = GltfLoader::Parse(MakeGlb(Replace(kTriangleJson, from, to), bin), "", &info).has_value();
        return !loaded && !info.Error.empty();
    };
    // Accessors that would read outside the buffer.
    CHECK(bad(R"("componentType":5126,"count":3)", R"("componentType":5126,"count":4)"));
    CHECK(bad(R"("componentType":5126,"count":3)", R"("componentType":5126,"count":1e300)"));
    CHECK(bad(R"("componentType":5126,"count":3)", R"("componentType":5126,"count":-1)"));
    CHECK(bad(R"("byteOffset":36,"byteLength":6)", R"("byteOffset":40,"byteLength":6)"));
    CHECK(bad(R"("byteOffset":36,"byteLength":6)", R"("byteOffset":18446744073709551615,"byteLength":6)"));
    CHECK(bad(R"("byteLength":44})", R"("byteLength":4400})"));
    // Index pointing past the vertices.
    {
        std::vector<unsigned char> b = bin;
        b[36] = 7;
        GltfLoader::Info info;
        CHECK(!GltfLoader::Parse(MakeGlb(kTriangleJson, b), "", &info).has_value());
    }
    // A NORMAL accessor of the wrong shape is ignored, not read out of bounds.
    {
        const std::string json = Replace(Replace(kTriangleJson, R"("attributes":{"POSITION":0})", R"("attributes":{"POSITION":0,"NORMAL":1})"),
                                         R"("type":"SCALAR")", R"("type":"SCALAR")");
        auto mesh = GltfLoader::Parse(MakeGlb(json, bin), "", nullptr);
        REQUIRE(mesh.has_value());
        CHECK(NearlyEqual(mesh->Vertices[0].Normal, Vec3(0, 0, 1)));
    }
    // Container / JSON damage.
    std::vector<unsigned char> glb = MakeGlb(kTriangleJson, bin);
    glb.resize(glb.size() - 10);
    CHECK(!GltfLoader::Parse(glb, "", nullptr).has_value());
    CHECK(bad(R"("version":"2.0")", R"("version":"1.0")"));
    CHECK(bad(R"({"asset")", R"({"asset" "x")"));
    const std::vector<unsigned char> garbage = {'g', 'l', 'T', 'F', 1, 2, 3};
    CHECK(!GltfLoader::Parse(garbage, "", nullptr).has_value());
    // External buffers may not escape to absolute paths or other schemes.
    CHECK(bad(R"("buffers":[{"byteLength":44}])", R"("buffers":[{"byteLength":44,"uri":"/etc/passwd"}])"));
    CHECK(bad(R"("buffers":[{"byteLength":44}])", R"("buffers":[{"byteLength":44,"uri":"http://example.com/a.bin"}])"));
}

// Materials: slots merge materials that differ only in base color (baked into
// vertex colors); textures, samplers, alpha modes and extensions come through.
LAPIS_TEST(Assets, GltfMaterialSlotsAndTextures) {
    std::vector<unsigned char> bin(68, 0);
    const float pos[9] = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    const unsigned short idx[3] = {0, 1, 2};
    const float uv[6] = {0, 0, 1, 0, 0, 0.25f};
    std::memcpy(bin.data(), pos, sizeof(pos));
    std::memcpy(bin.data() + 36, idx, sizeof(idx));
    std::memcpy(bin.data() + 44, uv, sizeof(uv));
    const std::string prim = R"({"attributes":{"POSITION":0,"TEXCOORD_0":2},"indices":1,"material":)";
    const std::string json =
        R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0}],)"
        R"("meshes":[{"primitives":[)" + prim + "0}," + prim + "1}," + prim + "2}," + prim + "3}]}],"
        R"("materials":[)"
        R"({"name":"RedBrick","pbrMetallicRoughness":{"baseColorFactor":[1,0,0,1],"baseColorTexture":{"index":0},"roughnessFactor":0.3,"metallicFactor":0}},)"
        R"({"name":"Blue","pbrMetallicRoughness":{"baseColorFactor":[0,0,1,1],"roughnessFactor":0.3,"metallicFactor":0}},)"
        R"({"name":"GreenBrick","pbrMetallicRoughness":{"baseColorFactor":[0,1,0,1],"baseColorTexture":{"index":0},"roughnessFactor":0.3,"metallicFactor":0}},)"
        R"({"name":"Leaf","pbrMetallicRoughness":{"baseColorTexture":{"index":0}},"alphaMode":"MASK","alphaCutoff":0.4,"doubleSided":true,)"
        R"("normalTexture":{"index":0,"scale":0.5},"emissiveFactor":[1,0.5,0],"extensions":{"KHR_materials_emissive_strength":{"emissiveStrength":2}}}],)"
        R"("textures":[{"source":0,"sampler":0}],"samplers":[{"magFilter":9728,"wrapS":33071}],)"
        R"("images":[{"uri":"data:image/png;base64,TGFwaXM="}],)"
        R"("buffers":[{"byteLength":68}],)"
        R"("bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":36},{"buffer":0,"byteOffset":36,"byteLength":6},{"buffer":0,"byteOffset":44,"byteLength":24}],)"
        R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},{"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"},)"
        R"({"bufferView":2,"componentType":5126,"count":3,"type":"VEC2"}]})";
    GltfLoader::Info info;
    auto model = GltfLoader::ParseModel(MakeGlb(json, bin), "", &info);
    REQUIRE(model.has_value());
    CHECK(info.Materials == 4 && info.Primitives == 4 && info.Images == 1);
    REQUIRE(model->Materials.size() == 3);   // RedBrick + GreenBrick share a slot
    CHECK(model->Materials[0].Name == "RedBrick" && model->Materials[1].Name == "Blue" && model->Materials[2].Name == "Leaf");
    REQUIRE(model->Mesh.SubMeshes.size() == 3);
    CHECK(model->Mesh.SubMeshes[0].IndexCount == 6 && model->Mesh.SubMeshes[0].MaterialSlot == 0);
    CHECK(model->Mesh.SubMeshes[1].FirstIndex == 6 && model->Mesh.SubMeshes[1].IndexCount == 3);
    CHECK(model->Mesh.Vertices[0].Color == PackColor({1, 0, 0, 1}));
    CHECK(model->Mesh.Vertices[3].Color == PackColor({0, 0, 1, 1}));
    CHECK(model->Mesh.Vertices[6].Color == PackColor({0, 1, 0, 1}));
    // glTF UVs start at the image's top: v is flipped for bottom-up images.
    CHECK(NearlyEqual(model->Mesh.Vertices[1].UV, Vec2(1, 1)) && NearlyEqual(model->Mesh.Vertices[2].UV, Vec2(0, 0.75f)));
    const GltfLoader::MaterialInfo& leaf = model->Materials[2];
    CHECK(leaf.Alpha == AlphaMode::Masked && std::abs(leaf.AlphaCutoff - 0.4f) < 1e-6f && leaf.DoubleSided);
    CHECK(leaf.BaseColor.Image == 0 && leaf.BaseColor.Filter == TextureFilter::Nearest && leaf.BaseColor.Wrap == TextureWrap::Clamp);
    CHECK(leaf.Normal.Valid() && std::abs(leaf.NormalScale - 0.5f) < 1e-6f);
    CHECK(NearlyEqual(leaf.Emissive, Vec3(2.0f, 1.0f, 0.0f)));
    CHECK(model->Materials[1].Roughness == 0.3f && !model->Materials[1].BaseColor.Valid());
    CHECK(std::string(model->Images[0].Data.begin(), model->Images[0].Data.end()) == "Lapis");
}

LAPIS_TEST(Assets, GltfRejectsCompressionAndListsExternalFiles) {
    const std::string json = Replace(kTriangleJson, R"({"asset":{"version":"2.0"},)",
                                     R"({"asset":{"version":"2.0"},"extensionsRequired":["KHR_draco_mesh_compression"],)");
    GltfLoader::Info info;
    CHECK(!GltfLoader::Parse(MakeGlb(json, TriangleBin()), "", &info).has_value());
    CHECK(info.Error.find("compression") != std::string::npos);

    const auto dir = std::filesystem::temp_directory_path() / "lapis_gltf_external";
    std::filesystem::create_directories(dir);
    const std::string gltf = R"({"asset":{"version":"2.0"},"buffers":[{"uri":"mesh%20data.bin","byteLength":4}],)"
                             R"("images":[{"uri":"textures/albedo.png"},{"uri":"data:image/png;base64,AAAA"},{"uri":"/etc/passwd"}]})";
    const std::string path = (dir / "model.gltf").string();
    FileSystem::WriteText(path, gltf);
    const auto files = GltfLoader::ExternalFiles(path);
    CHECK(files.size() == 2 && files[0] == "mesh data.bin" && files[1] == "textures/albedo.png");
    std::filesystem::remove_all(dir);
}
