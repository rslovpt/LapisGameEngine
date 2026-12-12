// JPEG decoder (ITU-T T.81): baseline / extended sequential and progressive
// DCT with Huffman coding, 8-bit samples, gray / YCbCr / RGB / CMYK / YCCK,
// any sampling factors, restart markers.
//
// The inverse DCT (libjpeg's accurate integer "islow" algorithm), chroma
// upsampling (libjpeg's "fancy" triangle filters for 2:1 factors) and the
// YCbCr -> RGB tables follow libjpeg's defaults, so images decode to the same
// pixels as libjpeg-turbo (and everything built on it: Pillow, browsers...).
//
// Not supported (rare, fail with a message): arithmetic coding, lossless and
// hierarchical JPEG, 12-bit samples. The input is untrusted: every marker
// segment is bounds checked, Huffman codes are validated, and arithmetic is
// done in 64 bits where corrupt coefficients could overflow.

#include <algorithm>
#include <cstring>
#include <memory>

#include "Lapis/Assets/ImageLoader.h"

namespace Lapis::ImageLoader {

namespace {

// Natural (row-major) index of the k-th coefficient in zig-zag order.
constexpr u8 ZigZag[64] = {0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,
                           12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6,  7,  14, 21, 28,
                           35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
                           58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};

inline u8 Clamp255(long long v) { return (u8)(v < 0 ? 0 : v > 255 ? 255 : v); }
inline long long Descale(long long x, int n) { return (x + (1LL << (n - 1))) >> n; }

// ---------------------------------------------------------------------------
// Huffman tables (codes are MSB first)
// ---------------------------------------------------------------------------
constexpr int FastBits = 9;

struct Huffman {
    bool Present = false;
    u16  Fast[1 << FastBits];   // (length << 8) | symbol for codes of <= FastBits bits, 0 = longer
    u8   Size[257];             // code length by sorted index (0-terminated)
    u8   Value[256];            // symbol by sorted index
    u32  MaxCode[18];           // per length: end of its codes, left-aligned to 16 bits
    int  Delta[17];             // sorted index - code, per length

    bool Build(const u8* counts, const u8* values, int total) {
        int k = 0;
        for (int len = 1; len <= 16; ++len)
            for (int i = 0; i < counts[len - 1]; ++i) Size[k++] = (u8)len;
        Size[k] = 0;
        u16 codes[256];
        int code = 0;
        k = 0;
        for (int len = 1; len <= 16; ++len) {
            Delta[len] = k - code;
            if (Size[k] == len) {
                while (Size[k] == len) codes[k++] = (u16)code++;
                if (code - 1 >= (1 << len)) return false;   // over-subscribed
            }
            MaxCode[len] = (u32)code << (16 - len);
            code <<= 1;
        }
        MaxCode[17] = 0xFFFFFFFFu;
        std::memcpy(Value, values, (size_t)total);
        std::memset(Fast, 0, sizeof(Fast));
        for (int i = 0; i < k; ++i) {
            const int s = Size[i];
            if (s > FastBits) continue;
            const int first = codes[i] << (FastBits - s);
            for (int j = 0; j < (1 << (FastBits - s)); ++j) Fast[first + j] = (u16)((s << 8) | Value[i]);
        }
        Present = true;
        return true;
    }
};

// ---------------------------------------------------------------------------
// Entropy-coded data reader: MSB-first bits, 0xFF00 byte stuffing; stops at
// the next marker (or the end of the file) and feeds zero bits from there.
// ---------------------------------------------------------------------------
struct BitReader {
    const u8* P = nullptr;
    const u8* End = nullptr;
    u32  Buf = 0;
    int  Count = 0;
    bool Stopped = false;   // reached a marker / the end: only zero bits follow

    void Begin(const u8* p, const u8* end) { P = p; End = end; Buf = 0; Count = 0; Stopped = false; }

    void Fill() {
        while (Count <= 24) {
            u32 b = 0;
            if (!Stopped) {
                if (P >= End) {
                    Stopped = true;
                } else if (*P != 0xFF) {
                    b = *P++;
                } else {
                    const u8* q = P + 1;
                    while (q < End && *q == 0xFF) ++q;   // fill bytes
                    if (q < End && *q == 0x00) { b = 0xFF; P = q + 1; }   // stuffed 0xFF
                    else Stopped = true;                                // a marker: leave P on its 0xFF
                }
            }
            Buf |= b << (24 - Count);
            Count += 8;
        }
    }
    int Bits(int n) {   // 1..16
        if (Count < n) Fill();
        const int v = (int)(Buf >> (32 - n));
        Buf <<= n;
        Count -= n;
        return v;
    }
    int Bit() { return Bits(1); }
    // Reads n bits and sign-extends them as a JPEG magnitude category value.
    int Receive(int n) {
        if (n == 0) return 0;
        const int v = Bits(n);
        return v < (1 << (n - 1)) ? v - (1 << n) + 1 : v;
    }
    int Decode(const Huffman& h) {
        if (Count < 16) Fill();
        const u32 fast = h.Fast[Buf >> (32 - FastBits)];
        if (fast) {
            const int s = (int)(fast >> 8);
            Buf <<= s;
            Count -= s;
            return (int)(fast & 255);
        }
        const u32 top = Buf >> 16;
        int len = FastBits + 1;
        while (top >= h.MaxCode[len]) ++len;
        if (len > 16) return -1;
        const int index = (int)(Buf >> (32 - len)) + h.Delta[len];
        if (index < 0 || index > 255 || h.Size[index] != len) return -1;
        Buf <<= len;
        Count -= len;
        return h.Value[index];
    }
};

// ---------------------------------------------------------------------------
// Inverse DCT: libjpeg's jidctint.c ("islow", Loeffler-Ligtenberg-Moschytz
// with 12 multiplies), bit-exact with libjpeg(-turbo) for valid data.
// `in` holds dequantized coefficients in natural order.
// ---------------------------------------------------------------------------
constexpr long long F_0_298631336 = 2446, F_0_390180644 = 3196, F_0_541196100 = 4433, F_0_765366865 = 6270,
                    F_0_899976223 = 7373, F_1_175875602 = 9633, F_1_501321110 = 12299, F_1_847759065 = 15137,
                    F_1_961570560 = 16069, F_2_053119869 = 16819, F_2_562915447 = 20995, F_3_072711026 = 25172;
constexpr int ConstBits = 13, Pass1Bits = 2;

template <typename T, typename Out>
inline void Idct1D(const T* v, int step, Out&& out) {
    using I = long long;
    I z2 = v[2 * step], z3 = v[6 * step];
    I z1 = (z2 + z3) * F_0_541196100;
    const I t2 = z1 - z3 * F_1_847759065;
    const I t3 = z1 + z2 * F_0_765366865;
    z2 = v[0];
    z3 = v[4 * step];
    const I t0 = (z2 + z3) * (1LL << ConstBits);
    const I t1 = (z2 - z3) * (1LL << ConstBits);
    const I e10 = t0 + t3, e13 = t0 - t3, e11 = t1 + t2, e12 = t1 - t2;

    I o0 = v[7 * step], o1 = v[5 * step], o2 = v[3 * step], o3 = v[1 * step];
    z1 = o0 + o3;
    z2 = o1 + o2;
    z3 = o0 + o2;
    I z4 = o1 + o3;
    const I z5 = (z3 + z4) * F_1_175875602;
    o0 *= F_0_298631336;
    o1 *= F_2_053119869;
    o2 *= F_3_072711026;
    o3 *= F_1_501321110;
    z1 *= -F_0_899976223;
    z2 *= -F_2_562915447;
    z3 = z3 * -F_1_961570560 + z5;
    z4 = z4 * -F_0_390180644 + z5;
    o0 += z1 + z3;
    o1 += z2 + z4;
    o2 += z2 + z3;
    o3 += z1 + z4;
    out(0, e10 + o3); out(7, e10 - o3);
    out(1, e11 + o2); out(6, e11 - o2);
    out(2, e12 + o1); out(5, e12 - o1);
    out(3, e13 + o0); out(4, e13 - o0);
}

void IdctBlock(const int* in, u8* out, int stride) {
    long long ws[64];
    for (int c = 0; c < 8; ++c) {
        const int* col = in + c;
        if (!(col[8] | col[16] | col[24] | col[32] | col[40] | col[48] | col[56])) {
            const long long dc = (long long)col[0] * (1LL << Pass1Bits);
            for (int r = 0; r < 8; ++r) ws[r * 8 + c] = dc;
            continue;
        }
        Idct1D(col, 8, [&](int r, long long v) { ws[r * 8 + c] = Descale(v, ConstBits - Pass1Bits); });
    }
    for (int r = 0; r < 8; ++r) {
        const long long* row = ws + r * 8;
        u8* o = out + (size_t)r * stride;
        if (!(row[1] | row[2] | row[3] | row[4] | row[5] | row[6] | row[7])) {
            std::memset(o, Clamp255(Descale(row[0], Pass1Bits + 3) + 128), 8);
            continue;
        }
        Idct1D(row, 1, [&](int x, long long v) { o[x] = Clamp255(Descale(v, ConstBits + Pass1Bits + 3) + 128); });
    }
}

// libjpeg's YCbCr -> RGB tables (jdcolor.c). Green is (CbG + CrG) >> 16.
struct ColorTables {
    int CrR[256], CbB[256], CrG[256], CbG[256];
    u8  Limit[256 + 512];   // clamp to 0..255 for indices -256..511 (offset 256)
    ColorTables() {
        constexpr int Scale = 16;
        constexpr int Half = 1 << (Scale - 1);
        auto fix = [](double x) { return (int)(x * (1 << Scale) + 0.5); };
        for (int i = 0; i < 256; ++i) {
            const int x = i - 128;
            CrR[i] = (fix(1.40200) * x + Half) >> Scale;
            CbB[i] = (fix(1.77200) * x + Half) >> Scale;
            CrG[i] = -fix(0.71414) * x;
            CbG[i] = -fix(0.34414) * x + Half;
        }
        for (int i = 0; i < 768; ++i) Limit[i] = (u8)std::clamp(i - 256, 0, 255);
    }
};
const ColorTables& Colors() { static const ColorTables t; return t; }

// ---------------------------------------------------------------------------
// Decoder
// ---------------------------------------------------------------------------
struct Component {
    int Id = 0, H = 1, V = 1, Tq = 0;
    int Td = 0, Ta = 0;               // Huffman tables of the current scan
    int Width = 0, Height = 0;        // real size in samples (after subsampling)
    int BlocksW = 0, BlocksH = 0;     // blocks that cover the real size
    int Stride = 0, Rows = 0;         // plane size: whole MCUs
    int DcPred = 0;
    int Quant[64] = {};               // latched at the component's first scan (natural order)
    bool Latched = false;
    std::vector<u8> Plane;            // decoded samples, top-down
    std::vector<i16> Coefs;           // progressive: 64 per block, whole MCUs
};

class Decoder {
public:
    Decoder(const u8* data, size_t size) : m_Data(data), m_End(data + size) {}

    std::optional<Image> Run(std::string& error) {
        if (!ParseAll()) { error = m_Error.empty() ? "corrupt JPEG" : m_Error; return std::nullopt; }
        return Output();
    }

private:
    const u8* m_Data;
    const u8* m_End;
    std::string m_Error;

    int  m_Quant[4][64] = {};          // zig-zag order as stored
    bool m_QuantPresent[4] = {};
    Huffman m_DC[4], m_AC[4];

    bool m_HaveFrame = false, m_Progressive = false;
    int  m_Width = 0, m_Height = 0, m_Hmax = 1, m_Vmax = 1, m_McusX = 0, m_McusY = 0;
    Component m_Comp[4];
    int  m_NumComp = 0;
    int  m_RestartInterval = 0;
    int  m_AdobeTransform = -1;        // APP14 "Adobe" color transform, -1 if absent
    int  m_Scans = 0;

    int  m_ScanComp[4] = {}, m_ScanCount = 0, m_Ss = 0, m_Se = 0, m_Ah = 0, m_Al = 0, m_EobRun = 0;
    BitReader m_Bits;

    bool Fail(const char* why) { if (m_Error.empty()) m_Error = why; return false; }

    static u16 BE16(const u8* p) { return u16((p[0] << 8) | p[1]); }

    bool ParseAll() {
        const u8* p = m_Data;
        if (m_End - p < 2 || p[0] != 0xFF || p[1] != 0xD8) return Fail("not a JPEG file");
        p += 2;
        for (;;) {
            // Next marker: skip garbage up to 0xFF, then fill bytes.
            while (p < m_End && *p != 0xFF) ++p;
            while (p < m_End && *p == 0xFF) ++p;
            if (p >= m_End) break;   // no EOI: use what was decoded (truncated files still show)
            const u8 marker = *p++;
            if (marker == 0xD9) break;                                   // EOI
            if (marker == 0xD8 || (marker >= 0xD0 && marker <= 0xD7) || marker == 0x01) continue;   // no payload
            if (m_End - p < 2) return Fail("truncated JPEG marker");
            const size_t len = BE16(p);
            if (len < 2 || (size_t)(m_End - p) < len) return Fail("truncated JPEG segment");
            const u8* seg = p + 2;
            const size_t n = len - 2;
            p += len;
            switch (marker) {
                case 0xC0: case 0xC1: case 0xC2:
                    if (!Frame(seg, n, marker == 0xC2)) return false;
                    break;
                case 0xC3: case 0xC5: case 0xC6: case 0xC7: case 0xCB: case 0xCD: case 0xCE: case 0xCF:
                    return Fail("lossless / hierarchical JPEG is not supported");
                case 0xC9: case 0xCA: case 0xCC:
                    return Fail("arithmetic-coded JPEG is not supported");
                case 0xC4: if (!Huffmans(seg, n)) return false; break;
                case 0xDB: if (!Quantization(seg, n)) return false; break;
                case 0xDD:
                    if (n < 2) return Fail("bad JPEG restart interval");
                    m_RestartInterval = BE16(seg);
                    break;
                case 0xEE:   // APP14: Adobe color transform
                    if (n >= 12 && std::memcmp(seg, "Adobe", 5) == 0) m_AdobeTransform = seg[11];
                    break;
                case 0xDA: {
                    if (!ScanHeader(seg, n)) return false;
                    if (!DecodeScan(p)) return false;
                    p = m_Bits.P;   // the marker that ended the entropy-coded data
                    ++m_Scans;
                    break;
                }
                default: break;   // APPn, COM, DNL, ...
            }
        }
        if (!m_HaveFrame) return Fail("JPEG has no image frame");
        if (m_Scans == 0) return Fail("JPEG has no image data");
        return true;
    }

    bool Quantization(const u8* s, size_t n) {
        while (n > 0) {
            const int precision = s[0] >> 4, id = s[0] & 15;
            const size_t need = 1 + 64 * (precision ? 2 : 1);
            if (id > 3 || precision > 1 || n < need) return Fail("bad JPEG quantization table");
            for (int k = 0; k < 64; ++k) m_Quant[id][k] = precision ? BE16(s + 1 + k * 2) : s[1 + k];
            m_QuantPresent[id] = true;
            s += need;
            n -= need;
        }
        return true;
    }

    bool Huffmans(const u8* s, size_t n) {
        while (n > 0) {
            if (n < 17) return Fail("bad JPEG Huffman table");
            const int cls = s[0] >> 4, id = s[0] & 15;
            if (cls > 1 || id > 3) return Fail("bad JPEG Huffman table id");
            int total = 0;
            for (int i = 0; i < 16; ++i) total += s[1 + i];
            if (total > 256 || n < (size_t)(17 + total)) return Fail("bad JPEG Huffman table");
            Huffman& h = cls == 0 ? m_DC[id] : m_AC[id];
            if (!h.Build(s + 1, s + 17, total)) return Fail("invalid JPEG Huffman code lengths");
            s += 17 + total;
            n -= 17 + (size_t)total;
        }
        return true;
    }

    bool Frame(const u8* s, size_t n, bool progressive) {
        if (m_HaveFrame) return Fail("JPEG has more than one frame");
        if (n < 6) return Fail("bad JPEG frame header");
        if (s[0] != 8) return Fail("only 8-bit JPEGs are supported");
        m_Height = BE16(s + 1);
        m_Width = BE16(s + 3);
        m_NumComp = s[5];
        if (m_Width == 0 || m_Height == 0) return Fail("JPEG without a size (DNL) is not supported");
        if ((u32)m_Width > MaxImageDimension || (u32)m_Height > MaxImageDimension ||
            (u64)m_Width * (u64)m_Height > MaxImagePixels)
            return Fail("JPEG size is out of range");
        if (m_NumComp != 1 && m_NumComp != 3 && m_NumComp != 4) return Fail("unsupported JPEG component count");
        if (n < 6 + 3 * (size_t)m_NumComp) return Fail("bad JPEG frame header");
        for (int i = 0; i < m_NumComp; ++i) {
            Component& c = m_Comp[i];
            c.Id = s[6 + i * 3];
            c.H = s[7 + i * 3] >> 4;
            c.V = s[7 + i * 3] & 15;
            c.Tq = s[8 + i * 3];
            if (c.H < 1 || c.H > 4 || c.V < 1 || c.V > 4 || c.Tq > 3) return Fail("bad JPEG sampling factors");
            m_Hmax = std::max(m_Hmax, c.H);
            m_Vmax = std::max(m_Vmax, c.V);
        }
        m_McusX = (m_Width + 8 * m_Hmax - 1) / (8 * m_Hmax);
        m_McusY = (m_Height + 8 * m_Vmax - 1) / (8 * m_Vmax);
        // Every block costs at least one bit of entropy-coded data: a tiny
        // file cannot claim a huge image (and make us allocate for it).
        u64 blocks = 0;
        for (int i = 0; i < m_NumComp; ++i) {
            Component& c = m_Comp[i];
            c.Width = (m_Width * c.H + m_Hmax - 1) / m_Hmax;
            c.Height = (m_Height * c.V + m_Vmax - 1) / m_Vmax;
            c.BlocksW = (c.Width + 7) / 8;
            c.BlocksH = (c.Height + 7) / 8;
            c.Stride = m_McusX * c.H * 8;
            c.Rows = m_McusY * c.V * 8;
            blocks += (u64)c.BlocksW * (u64)c.BlocksH;
        }
        if ((u64)(m_End - m_Data) * 8 < blocks / (u64)m_NumComp) return Fail("JPEG data is too short for its size");
        for (int i = 0; i < m_NumComp; ++i) {
            Component& c = m_Comp[i];
            c.Plane.assign((size_t)c.Stride * c.Rows, 128);
            if (progressive) c.Coefs.assign((size_t)(c.Stride / 8) * (c.Rows / 8) * 64, 0);
        }
        m_Progressive = progressive;
        m_HaveFrame = true;
        return true;
    }

    bool ScanHeader(const u8* s, size_t n) {
        if (!m_HaveFrame) return Fail("JPEG scan before the frame header");
        if (n < 1) return Fail("bad JPEG scan header");
        m_ScanCount = s[0];
        if (m_ScanCount < 1 || m_ScanCount > 4 || n < 4 + 2 * (size_t)m_ScanCount) return Fail("bad JPEG scan header");
        for (int i = 0; i < m_ScanCount; ++i) {
            const int id = s[1 + i * 2], tables = s[2 + i * 2];
            int index = -1;
            for (int c = 0; c < m_NumComp; ++c) if (m_Comp[c].Id == id) index = c;
            if (index < 0) return Fail("JPEG scan references an unknown component");
            for (int j = 0; j < i; ++j) if (m_ScanComp[j] == index) return Fail("JPEG scan lists a component twice");
            m_ScanComp[i] = index;
            Component& c = m_Comp[index];
            c.Td = tables >> 4;
            c.Ta = tables & 15;
            if (c.Td > 3 || c.Ta > 3) return Fail("bad JPEG Huffman table selector");
            if (!c.Latched) {
                if (!m_QuantPresent[c.Tq]) return Fail("JPEG quantization table is missing");
                for (int k = 0; k < 64; ++k) c.Quant[ZigZag[k]] = m_Quant[c.Tq][k];
                c.Latched = true;
            }
        }
        const u8* t = s + 1 + 2 * m_ScanCount;
        m_Ss = t[0];
        m_Se = t[1];
        m_Ah = t[2] >> 4;
        m_Al = t[2] & 15;
        if (m_Progressive) {
            if (m_Ss > m_Se || m_Se > 63 || m_Ah > 13 || m_Al > 13) return Fail("bad JPEG progressive scan");
            if (m_Ss == 0 && m_Se != 0) return Fail("bad JPEG progressive scan");
            if (m_Ss > 0 && m_ScanCount != 1) return Fail("progressive AC scan with several components");
        }
        // The tables this scan needs.
        for (int i = 0; i < m_ScanCount; ++i) {
            const Component& c = m_Comp[m_ScanComp[i]];
            const bool needDC = !m_Progressive || (m_Ss == 0 && m_Ah == 0);
            const bool needAC = !m_Progressive || m_Ss > 0;
            if ((needDC && !m_DC[c.Td].Present) || (needAC && !m_AC[c.Ta].Present)) return Fail("JPEG Huffman table is missing");
        }
        return true;
    }

    // Restart marker: byte-align, skip to the RSTn marker, reset predictors.
    void Restart() {
        m_Bits.Buf = 0;
        m_Bits.Count = 0;
        const u8* p = m_Bits.P;
        while (p + 1 < m_End && !(p[0] == 0xFF && p[1] != 0x00 && p[1] != 0xFF)) ++p;
        if (p + 1 < m_End && p[1] >= 0xD0 && p[1] <= 0xD7) { m_Bits.P = p + 2; m_Bits.Stopped = false; }
        else { m_Bits.P = p; m_Bits.Stopped = true; }   // some other marker: the data is damaged
        for (int i = 0; i < m_NumComp; ++i) m_Comp[i].DcPred = 0;
        m_EobRun = 0;
    }

    bool DecodeScan(const u8* data) {
        m_Bits.Begin(data, m_End);
        for (int i = 0; i < m_NumComp; ++i) m_Comp[i].DcPred = 0;
        m_EobRun = 0;
        int restartsLeft = m_RestartInterval;
        auto afterUnit = [&](bool last) {
            if (m_RestartInterval && --restartsLeft == 0 && !last) {
                Restart();
                restartsLeft = m_RestartInterval;
            }
        };
        if (m_ScanCount == 1) {   // non-interleaved: the component's own block grid
            Component& c = m_Comp[m_ScanComp[0]];
            for (int by = 0; by < c.BlocksH; ++by)
                for (int bx = 0; bx < c.BlocksW; ++bx) {
                    if (!Block(c, bx, by)) return false;
                    afterUnit(by == c.BlocksH - 1 && bx == c.BlocksW - 1);
                }
        } else {                  // interleaved: MCUs of H x V blocks per component
            for (int my = 0; my < m_McusY; ++my)
                for (int mx = 0; mx < m_McusX; ++mx) {
                    for (int i = 0; i < m_ScanCount; ++i) {
                        Component& c = m_Comp[m_ScanComp[i]];
                        for (int v = 0; v < c.V; ++v)
                            for (int h = 0; h < c.H; ++h)
                                if (!Block(c, mx * c.H + h, my * c.V + v)) return false;
                    }
                    afterUnit(my == m_McusY - 1 && mx == m_McusX - 1);
                }
        }
        // Leave the reader on the marker that follows the scan.
        const u8* p = m_Bits.P;
        while (p < m_End && !(p[0] == 0xFF && p + 1 < m_End && p[1] != 0x00 && p[1] != 0xFF)) ++p;
        m_Bits.P = p;
        return true;
    }

    bool Block(Component& c, int bx, int by) {
        if (!m_Progressive) {
            int coef[64];
            if (!Sequential(c, coef)) return false;
            IdctBlock(coef, &c.Plane[(size_t)by * 8 * c.Stride + (size_t)bx * 8], c.Stride);
            return true;
        }
        i16* blk = &c.Coefs[((size_t)by * (c.Stride / 8) + (size_t)bx) * 64];
        if (m_Ss == 0) return m_Ah == 0 ? DcFirst(c, blk) : DcRefine(blk);
        return m_Ah == 0 ? AcFirst(c, blk) : AcRefine(c, blk);
    }

    bool Sequential(Component& c, int* coef) {
        std::memset(coef, 0, 64 * sizeof(int));
        const int t = m_Bits.Decode(m_DC[c.Td]);
        if (t < 0 || t > 11) return Fail("corrupt JPEG data (DC)");
        c.DcPred = std::clamp(c.DcPred + m_Bits.Receive(t), -32767, 32767);
        coef[0] = c.DcPred * c.Quant[0];
        const Huffman& ac = m_AC[c.Ta];
        for (int k = 1; k < 64;) {
            const int rs = m_Bits.Decode(ac);
            if (rs < 0) return Fail("corrupt JPEG data (AC)");
            const int r = rs >> 4, s = rs & 15;
            if (s == 0) {
                if (r != 15) break;   // end of block
                k += 16;              // 16 zeros
                continue;
            }
            k += r;
            if (k > 63) return Fail("corrupt JPEG data (AC run)");
            const int z = ZigZag[k++];
            coef[z] = m_Bits.Receive(s) * c.Quant[z];
        }
        return true;
    }

    bool DcFirst(Component& c, i16* blk) {
        const int t = m_Bits.Decode(m_DC[c.Td]);
        if (t < 0 || t > 11) return Fail("corrupt JPEG data (DC)");
        c.DcPred = std::clamp(c.DcPred + m_Bits.Receive(t), -32767, 32767);
        blk[0] = (i16)(c.DcPred * (1 << m_Al));
        return true;
    }

    bool DcRefine(i16* blk) {
        if (m_Bits.Bit()) blk[0] = (i16)(blk[0] | (1 << m_Al));
        return true;
    }

    bool AcFirst(Component& c, i16* blk) {
        if (m_EobRun > 0) { --m_EobRun; return true; }
        const Huffman& ac = m_AC[c.Ta];
        for (int k = m_Ss; k <= m_Se;) {
            const int rs = m_Bits.Decode(ac);
            if (rs < 0) return Fail("corrupt JPEG data (AC)");
            const int r = rs >> 4, s = rs & 15;
            if (s == 0) {
                if (r < 15) {   // end-of-band run
                    m_EobRun = (1 << r) - 1;
                    if (r) m_EobRun += m_Bits.Bits(r);
                    break;
                }
                k += 16;
                continue;
            }
            k += r;
            if (k > 63) return Fail("corrupt JPEG data (AC run)");
            blk[ZigZag[k++]] = (i16)(m_Bits.Receive(s) * (1 << m_Al));
        }
        return true;
    }

    // Successive approximation refinement of AC coefficients (T.81 G.1.2.3).
    bool AcRefine(Component& c, i16* blk) {
        const int p1 = 1 << m_Al, m1 = -p1;
        auto refine = [&](i16& coef) {
            if (m_Bits.Bit() && (coef & p1) == 0) coef = (i16)(coef + (coef >= 0 ? p1 : m1));
        };
        int k = m_Ss;
        if (m_EobRun == 0) {
            const Huffman& ac = m_AC[c.Ta];
            while (k <= m_Se) {
                const int rs = m_Bits.Decode(ac);
                if (rs < 0) return Fail("corrupt JPEG data (AC refinement)");
                int r = rs >> 4;
                const int s = rs & 15;
                int value = 0;
                if (s == 0) {
                    if (r < 15) {   // end-of-band run: the rest of this block is refined below
                        m_EobRun = 1 << r;
                        if (r) m_EobRun += m_Bits.Bits(r);
                        break;
                    }
                    // r == 15: skip 16 zero-history coefficients
                } else {
                    if (s != 1) return Fail("corrupt JPEG data (AC refinement size)");
                    value = m_Bits.Bit() ? p1 : m1;
                }
                // Refine nonzero coefficients on the way; place `value` after r zero ones.
                while (k <= m_Se) {
                    i16& coef = blk[ZigZag[k]];
                    if (coef != 0) {
                        refine(coef);
                    } else {
                        if (r == 0) {
                            if (value) coef = (i16)value;
                            ++k;
                            break;
                        }
                        --r;
                    }
                    ++k;
                }
            }
        }
        if (m_EobRun > 0) {
            for (; k <= m_Se; ++k) {
                i16& coef = blk[ZigZag[k]];
                if (coef != 0) refine(coef);
            }
            --m_EobRun;
        }
        return true;
    }

    // ---- output ----
    void FinishProgressive() {
        int coef[64];
        for (int i = 0; i < m_NumComp; ++i) {
            Component& c = m_Comp[i];
            const int blocksPerRow = c.Stride / 8;
            for (int by = 0; by < c.BlocksH; ++by)
                for (int bx = 0; bx < c.BlocksW; ++bx) {
                    const i16* blk = &c.Coefs[((size_t)by * blocksPerRow + bx) * 64];
                    for (int k = 0; k < 64; ++k) coef[k] = blk[k] * c.Quant[k];
                    IdctBlock(coef, &c.Plane[(size_t)by * 8 * c.Stride + (size_t)bx * 8], c.Stride);
                }
            c.Coefs = {};
        }
    }

    // Component samples for output row y at full resolution (libjpeg's
    // upsampling: "fancy" triangle filters for 2:1, replication otherwise).
    // `out` has room for m_Width + 8 samples.
    void UpsampleRow(const Component& c, int y, u8* out, std::vector<int>& colsum) const {
        const int hr = m_Hmax / c.H, vr = m_Vmax / c.V;
        const bool integral = m_Hmax % c.H == 0 && m_Vmax % c.V == 0;
        auto row = [&](int r) { return &c.Plane[(size_t)std::clamp(r, 0, c.Height - 1) * c.Stride]; };
        const int w = c.Width;
        if (hr == 1 && vr == 1 && integral) { std::memcpy(out, row(y), (size_t)m_Width); return; }
        const bool fancy = integral && ((hr == 2 && (vr == 1 || vr == 2) && w > 2) || (hr == 1 && vr == 2));
        if (!fancy) {
            const u8* src = row(y * c.V / m_Vmax);
            for (int x = 0; x < m_Width; ++x) out[x] = src[x * c.H / m_Hmax];
            return;
        }
        if (vr == 2) {   // vertical triangle: 3/4 nearer row + 1/4 the other one
            const int cy = y / 2;
            const u8* a = row(cy);
            const u8* b = row(y % 2 == 0 ? cy - 1 : cy + 1);
            if (hr == 1) {
                const int bias = y % 2 == 0 ? 1 : 2;
                for (int x = 0; x < w; ++x) out[x] = (u8)((a[x] * 3 + b[x] + bias) >> 2);
                return;
            }
            colsum.resize((size_t)w);
            int* cs = colsum.data();
            for (int x = 0; x < w; ++x) cs[x] = a[x] * 3 + b[x];
            // h2v2 (w > 2): 3/4 nearer column sum + 1/4 the other one.
            out[0] = (u8)((cs[0] * 4 + 8) >> 4);
            out[1] = (u8)((cs[0] * 3 + cs[1] + 7) >> 4);
            for (int x = 1; x < w - 1; ++x) {
                const int cur = cs[x] * 3;
                out[2 * x] = (u8)((cur + cs[x - 1] + 8) >> 4);
                out[2 * x + 1] = (u8)((cur + cs[x + 1] + 7) >> 4);
            }
            out[2 * w - 2] = (u8)((cs[w - 1] * 3 + cs[w - 2] + 8) >> 4);
            out[2 * w - 1] = (u8)((cs[w - 1] * 4 + 7) >> 4);
            return;
        }
        const u8* src = row(y);   // h2v1 (w > 2)
        out[0] = src[0];
        out[1] = (u8)((src[0] * 3 + src[1] + 2) >> 2);
        for (int x = 1; x < w - 1; ++x) {
            const int cur = src[x] * 3;
            out[2 * x] = (u8)((cur + src[x - 1] + 1) >> 2);
            out[2 * x + 1] = (u8)((cur + src[x + 1] + 2) >> 2);
        }
        out[2 * w - 2] = (u8)((src[w - 1] * 3 + src[w - 2] + 1) >> 2);
        out[2 * w - 1] = src[w - 1];
    }

    std::optional<Image> Output() {
        if (m_Progressive) FinishProgressive();
        Image img;
        img.Width = (u32)m_Width;
        img.Height = (u32)m_Height;
        img.Pixels.resize((size_t)m_Width * m_Height * 4);
        std::vector<u8> rows[4];
        for (int i = 0; i < m_NumComp; ++i) rows[i].resize((size_t)m_Width + 8);
        std::vector<int> colsum;
        const ColorTables& t = Colors();

        // Color model: Adobe transform wins; otherwise JFIF rules (3 comps = YCbCr unless ids spell RGB).
        bool ycc = m_NumComp == 3;
        if (m_NumComp == 3 && m_AdobeTransform == 0) ycc = false;
        if (m_NumComp == 3 && m_AdobeTransform < 0 && m_Comp[0].Id == 'R' && m_Comp[1].Id == 'G' && m_Comp[2].Id == 'B') ycc = false;
        const bool ycck = m_NumComp == 4 && m_AdobeTransform == 2;
        const u8* limit = t.Limit + 256;
        auto toRGB = [&](int y, int cb, int cr, u8* d) {
            d[0] = limit[y + t.CrR[cr]];
            d[1] = limit[y + ((t.CbG[cb] + t.CrG[cr]) >> 16)];
            d[2] = limit[y + t.CbB[cb]];
        };
        auto mul = [](int a, int b) { const int v = a * b + 128; return (u8)((v + (v >> 8)) >> 8); };   // a*b/255

        for (int y = 0; y < m_Height; ++y) {
            for (int i = 0; i < m_NumComp; ++i) UpsampleRow(m_Comp[i], y, rows[i].data(), colsum);
            u8* d = &img.Pixels[(size_t)(m_Height - 1 - y) * m_Width * 4];   // bottom-up rows
            const u8* c0 = rows[0].data();
            if (m_NumComp == 1) {
                for (int x = 0; x < m_Width; ++x, d += 4) { d[0] = d[1] = d[2] = c0[x]; d[3] = 255; }
                continue;
            }
            const u8* c1 = rows[1].data();
            const u8* c2 = rows[2].data();
            if (m_NumComp == 3) {
                if (ycc) for (int x = 0; x < m_Width; ++x, d += 4) { toRGB(c0[x], c1[x], c2[x], d); d[3] = 255; }
                else for (int x = 0; x < m_Width; ++x, d += 4) { d[0] = c0[x]; d[1] = c1[x]; d[2] = c2[x]; d[3] = 255; }
                continue;
            }
            // CMYK (Adobe files store inverted ink amounts): RGB = C * K / 255 etc.
            const u8* c3 = rows[3].data();
            for (int x = 0; x < m_Width; ++x, d += 4) {
                u8 cmy[3] = {c0[x], c1[x], c2[x]};
                if (ycck) {
                    u8 rgb[3];
                    toRGB(c0[x], c1[x], c2[x], rgb);
                    for (int k = 0; k < 3; ++k) cmy[k] = (u8)(255 - rgb[k]);
                }
                d[0] = mul(cmy[0], c3[x]);
                d[1] = mul(cmy[1], c3[x]);
                d[2] = mul(cmy[2], c3[x]);
                d[3] = 255;
            }
        }
        return img;
    }
};

} // namespace

std::optional<Image> LoadJPEG(const u8* data, size_t size, std::string* error) {
    if (!data || size < 4) { if (error) *error = "not a JPEG file"; return std::nullopt; }
    auto decoder = std::make_unique<Decoder>(data, size);   // tables are a few KB: keep them off the stack
    std::string why;
    auto img = decoder->Run(why);
    if (!img && error) *error = why;
    return img;
}

} // namespace Lapis::ImageLoader
