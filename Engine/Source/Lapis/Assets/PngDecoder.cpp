// PNG decoder (ISO/IEC 15948): every color type and bit depth, palettes,
// tRNS transparency, Adam7 interlacing. Output is RGBA8 with bottom-up rows
// like every Image. 16-bit samples keep their high byte; gamma / color
// profile chunks are ignored (textures are authored for sRGB anyway).
// Chunk CRCs are not checked: the zlib stream carries its own Adler-32.

#include <algorithm>
#include <cstdlib>
#include <cstring>

#include "Lapis/Assets/ImageLoader.h"
#include "Lapis/Core/Inflate.h"

namespace Lapis::ImageLoader {

namespace {

u32 BE32(const u8* p) { return (u32(p[0]) << 24) | (u32(p[1]) << 16) | (u32(p[2]) << 8) | u32(p[3]); }
u16 BE16(const u8* p) { return u16((p[0] << 8) | p[1]); }

struct PngInfo {
    u32 Width = 0, Height = 0;
    u8  Depth = 0, ColorType = 0, Interlace = 0;
    int Channels = 0;                 // samples per pixel
    u8  Palette[256][4] = {};         // RGBA; entries past PaletteSize stay opaque black
    int PaletteSize = 0;
    bool HasKey = false;              // tRNS for gray / RGB images: this exact color is transparent
    u16 Key[3] = {};

    size_t RowBytes(u32 width) const { return ((size_t)width * (size_t)Channels * Depth + 7) / 8; }
    int FilterStride() const { return std::max(1, Channels * Depth / 8); }   // bytes per complete pixel
};

bool ValidDepth(u8 colorType, u8 depth) {
    switch (colorType) {
        case 0: return depth == 1 || depth == 2 || depth == 4 || depth == 8 || depth == 16;
        case 3: return depth == 1 || depth == 2 || depth == 4 || depth == 8;
        case 2: case 4: case 6: return depth == 8 || depth == 16;
        default: return false;
    }
}

int ChannelCount(u8 colorType) {
    switch (colorType) { case 0: return 1; case 2: return 3; case 3: return 1; case 4: return 2; case 6: return 4; default: return 0; }
}

inline u8 Paeth(int a, int b, int c) {
    const int pa = std::abs(b - c), pb = std::abs(a - c), pc = std::abs(a + b - 2 * c);
    return (u8)(pa <= pb && pa <= pc ? a : pb <= pc ? b : c);
}

// Reverses the row filter in place. `prev` is the previous unfiltered row of
// the same pass (all zeros for the first row).
bool Unfilter(u8 filter, u8* row, const u8* prev, size_t n, int bpp) {
    const size_t b = (size_t)std::min<size_t>((size_t)bpp, n);
    switch (filter) {
        case 0: return true;
        case 1: for (size_t i = b; i < n; ++i) row[i] = u8(row[i] + row[i - b]); return true;
        case 2: for (size_t i = 0; i < n; ++i) row[i] = u8(row[i] + prev[i]); return true;
        case 3:
            for (size_t i = 0; i < b; ++i) row[i] = u8(row[i] + (prev[i] >> 1));
            for (size_t i = b; i < n; ++i) row[i] = u8(row[i] + ((row[i - b] + prev[i]) >> 1));
            return true;
        case 4:
            for (size_t i = 0; i < b; ++i) row[i] = u8(row[i] + prev[i]);
            for (size_t i = b; i < n; ++i) row[i] = u8(row[i] + Paeth(row[i - b], prev[i], prev[i - b]));
            return true;
        default: return false;
    }
}

// One unfiltered row of samples -> `width` RGBA8 pixels.
void ExpandRow(const PngInfo& png, const u8* s, u32 width, u8* d) {
    const u8 depth = png.Depth;
    if (depth == 16) {
        for (u32 x = 0; x < width; ++x, d += 4) {
            const u8* p = s + (size_t)x * png.Channels * 2;
            switch (png.ColorType) {
                case 0: d[0] = d[1] = d[2] = p[0]; d[3] = png.HasKey && BE16(p) == png.Key[0] ? 0 : 255; break;
                case 2:
                    d[0] = p[0]; d[1] = p[2]; d[2] = p[4];
                    d[3] = png.HasKey && BE16(p) == png.Key[0] && BE16(p + 2) == png.Key[1] && BE16(p + 4) == png.Key[2] ? 0 : 255;
                    break;
                case 4: d[0] = d[1] = d[2] = p[0]; d[3] = p[2]; break;
                default: d[0] = p[0]; d[1] = p[2]; d[2] = p[4]; d[3] = p[6]; break;
            }
        }
        return;
    }
    if (depth == 8) {
        switch (png.ColorType) {
            case 0:
                for (u32 x = 0; x < width; ++x, d += 4) { d[0] = d[1] = d[2] = s[x]; d[3] = png.HasKey && s[x] == png.Key[0] ? 0 : 255; }
                return;
            case 2:
                for (u32 x = 0; x < width; ++x, d += 4, s += 3) {
                    d[0] = s[0]; d[1] = s[1]; d[2] = s[2];
                    d[3] = png.HasKey && s[0] == png.Key[0] && s[1] == png.Key[1] && s[2] == png.Key[2] ? 0 : 255;
                }
                return;
            case 3:
                for (u32 x = 0; x < width; ++x, d += 4) std::memcpy(d, png.Palette[s[x]], 4);
                return;
            case 4:
                for (u32 x = 0; x < width; ++x, d += 4, s += 2) { d[0] = d[1] = d[2] = s[0]; d[3] = s[1]; }
                return;
            default:
                std::memcpy(d, s, (size_t)width * 4);
                return;
        }
    }
    // 1, 2 or 4 bits per sample: gray or palette indices, packed MSB first.
    const u32 mask = (1u << depth) - 1;
    const u32 scale = 255 / mask;   // 1 bit: 255, 2 bits: 85, 4 bits: 17
    for (u32 x = 0; x < width; ++x, d += 4) {
        const size_t bit = (size_t)x * depth;
        const u32 v = (u32)(s[bit >> 3] >> (8 - depth - (bit & 7))) & mask;
        if (png.ColorType == 3) {
            std::memcpy(d, png.Palette[v], 4);
        } else {
            d[0] = d[1] = d[2] = (u8)(v * scale);
            d[3] = png.HasKey && v == png.Key[0] ? 0 : 255;
        }
    }
}

struct Pass { u32 X0, Y0, DX, DY; };
constexpr Pass Adam7[7] = {{0, 0, 8, 8}, {4, 0, 8, 8}, {0, 4, 4, 8}, {2, 0, 4, 4}, {0, 2, 2, 4}, {1, 0, 2, 2}, {0, 1, 1, 2}};
constexpr Pass Single[1] = {{0, 0, 1, 1}};

} // namespace

std::optional<Image> LoadPNG(const u8* data, size_t size, std::string* error) {
    auto fail = [&](const char* why) -> std::optional<Image> { if (error) *error = why; return std::nullopt; };
    static constexpr u8 Signature[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    if (!data || size < 8 || std::memcmp(data, Signature, 8) != 0) return fail("not a PNG file");

    PngInfo png;
    for (auto& entry : png.Palette) entry[3] = 255;
    std::vector<u8> compressed;
    bool haveHeader = false, sawEnd = false;
    size_t pos = 8;
    while (pos + 12 <= size && !sawEnd) {
        const u32 len = BE32(data + pos);
        const u8* type = data + pos + 4;
        const u8* body = data + pos + 8;
        if (len > size - pos - 12) return fail("truncated PNG chunk");
        const auto is = [&](const char* t) { return std::memcmp(type, t, 4) == 0; };
        if (!haveHeader && !is("IHDR")) return fail("PNG does not start with IHDR");

        if (is("IHDR")) {
            if (haveHeader || len != 13) return fail("bad PNG header");
            png.Width = BE32(body);
            png.Height = BE32(body + 4);
            png.Depth = body[8];
            png.ColorType = body[9];
            png.Interlace = body[12];
            if (png.Width == 0 || png.Height == 0 || png.Width > MaxImageDimension || png.Height > MaxImageDimension ||
                (u64)png.Width * png.Height > MaxImagePixels)
                return fail("PNG size is out of range");
            if (!ValidDepth(png.ColorType, png.Depth)) return fail("invalid PNG color type / bit depth");
            if (body[10] != 0 || body[11] != 0 || png.Interlace > 1) return fail("unknown PNG compression / filter / interlace method");
            png.Channels = ChannelCount(png.ColorType);
            haveHeader = true;
        } else if (is("PLTE")) {
            if (len % 3 != 0 || len == 0 || len > 768) return fail("bad PNG palette");
            png.PaletteSize = (int)(len / 3);
            for (int i = 0; i < png.PaletteSize; ++i) {
                png.Palette[i][0] = body[i * 3];
                png.Palette[i][1] = body[i * 3 + 1];
                png.Palette[i][2] = body[i * 3 + 2];
            }
        } else if (is("tRNS")) {
            if (png.ColorType == 3) {
                for (u32 i = 0; i < std::min<u32>(len, 256); ++i) png.Palette[i][3] = body[i];
            } else if (png.ColorType == 0 && len >= 2) {
                png.HasKey = true;
                png.Key[0] = BE16(body);
            } else if (png.ColorType == 2 && len >= 6) {
                png.HasKey = true;
                for (int c = 0; c < 3; ++c) png.Key[c] = BE16(body + c * 2);
            }
        } else if (is("IDAT")) {
            compressed.insert(compressed.end(), body, body + len);
        } else if (is("IEND")) {
            sawEnd = true;
        }
        // Other chunks (gAMA, sRGB, iCCP, pHYs, text, ...) are not needed.
        pos += 12 + (size_t)len;
    }
    if (!haveHeader) return fail("PNG has no header");
    if (compressed.empty()) return fail("PNG has no image data");
    if (png.ColorType == 3 && png.PaletteSize == 0) return fail("PNG palette is missing");
    // 1-bit gray tRNS keys etc. are stored as 16-bit values: compare in the sample's own range.
    if (png.HasKey && png.Depth < 16) for (u16& k : png.Key) k = u16(k & ((1u << png.Depth) - 1));

    const bool interlaced = png.Interlace == 1;
    const Pass* passes = interlaced ? Adam7 : Single;
    const int passCount = interlaced ? 7 : 1;
    size_t expected = 0;
    u32 passW[7] = {}, passH[7] = {};
    for (int p = 0; p < passCount; ++p) {
        const Pass& ps = passes[p];
        passW[p] = png.Width > ps.X0 ? (png.Width - ps.X0 + ps.DX - 1) / ps.DX : 0;
        passH[p] = png.Height > ps.Y0 ? (png.Height - ps.Y0 + ps.DY - 1) / ps.DY : 0;
        if (passW[p] && passH[p]) expected += (size_t)passH[p] * (1 + png.RowBytes(passW[p]));
    }

    std::vector<u8> raw;
    raw.reserve(expected);
    const Inflate::Status status = Inflate::Zlib(compressed.data(), compressed.size(), raw, expected);
    if (status == Inflate::Status::Corrupt) return fail("corrupt PNG image data");
    // OutputLimit: more data than the image needs; the extra bytes are ignored (like libpng).
    if (raw.size() < expected) return fail("PNG image data is too short");
    compressed = {};

    Image img;
    img.Width = png.Width;
    img.Height = png.Height;
    img.Pixels.resize((size_t)png.Width * png.Height * 4);
    const int bpp = png.FilterStride();
    std::vector<u8> zeros(png.RowBytes(png.Width), 0);
    std::vector<u8> expanded(interlaced ? (size_t)png.Width * 4 : 0);
    u8* cursor = raw.data();
    for (int p = 0; p < passCount; ++p) {
        if (!passW[p] || !passH[p]) continue;
        const Pass& ps = passes[p];
        const size_t rowBytes = png.RowBytes(passW[p]);
        const u8* prev = zeros.data();
        for (u32 y = 0; y < passH[p]; ++y) {
            const u8 filter = cursor[0];
            u8* row = cursor + 1;
            if (!Unfilter(filter, row, prev, rowBytes, bpp)) return fail("invalid PNG row filter");
            const u32 dstY = png.Height - 1 - (ps.Y0 + y * ps.DY);   // bottom-up rows
            u8* dstRow = &img.Pixels[(size_t)dstY * png.Width * 4];
            if (!interlaced) {
                ExpandRow(png, row, passW[p], dstRow);
            } else {
                ExpandRow(png, row, passW[p], expanded.data());
                for (u32 x = 0; x < passW[p]; ++x)
                    std::memcpy(dstRow + (size_t)(ps.X0 + x * ps.DX) * 4, &expanded[(size_t)x * 4], 4);
            }
            prev = row;
            cursor += 1 + rowBytes;
        }
    }
    return img;
}

} // namespace Lapis::ImageLoader
