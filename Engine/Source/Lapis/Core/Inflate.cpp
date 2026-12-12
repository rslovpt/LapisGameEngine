#include "Lapis/Core/Inflate.h"

#include <algorithm>
#include <cstring>
#include <memory>

#if defined(__BYTE_ORDER__) && defined(__ORDER_BIG_ENDIAN__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#error "Inflate's bit reader assumes a little-endian CPU"
#endif

#if defined(_MSC_VER)
#define LAPIS_INFLATE_INLINE __forceinline
#else
#define LAPIS_INFLATE_INLINE inline __attribute__((always_inline))
#endif

namespace Lapis::Inflate {

namespace {

constexpr int FastBits = 10;                 // codes up to this length decode with one table lookup
constexpr u32 FastSize = 1u << FastBits;

// Reverses the low `bits` bits of v (Huffman codes are stored MSB-first).
inline u32 Reverse(u32 v, int bits) {
    v = ((v & 0xAAAAu) >> 1) | ((v & 0x5555u) << 1);
    v = ((v & 0xCCCCu) >> 2) | ((v & 0x3333u) << 2);
    v = ((v & 0xF0F0u) >> 4) | ((v & 0x0F0Fu) << 4);
    v = ((v & 0xFF00u) >> 8) | ((v & 0x00FFu) << 8);
    return v >> (16 - bits);
}

// Canonical Huffman decoder: one lookup for codes of up to FastBits bits,
// a length-by-length search (canonical codes are ordered) for longer ones.
struct Huffman {
    u16 Fast[FastSize];      // (length << 9) | symbol, 0 = longer code
    u32 MaxCode[17];         // per length: end of its codes, left-aligned to 16 bits
    u16 FirstCode[16];
    u16 FirstSymbol[16];
    u8  Size[288];           // code length by sorted position
    u16 Value[288];          // symbol by sorted position

    // False if the lengths over-subscribe the code space (incomplete codes are
    // allowed: their unused bit patterns fail when decoded).
    bool Build(const u8* lengths, int count) {
        int counts[16] = {};
        for (int i = 0; i < count; ++i) ++counts[lengths[i]];
        counts[0] = 0;
        std::memset(Fast, 0, sizeof(Fast));
        std::memset(Size, 0, sizeof(Size));
        int next[16] = {};
        int code = 0, sorted = 0;
        for (int len = 1; len < 16; ++len) {
            next[len] = code;
            FirstCode[len] = (u16)code;
            FirstSymbol[len] = (u16)sorted;
            code += counts[len];
            if (counts[len] && code - 1 >= (1 << len)) return false;
            MaxCode[len] = (u32)code << (16 - len);
            code <<= 1;
            sorted += counts[len];
        }
        MaxCode[16] = 0x10000;   // sentinel
        for (int i = 0; i < count; ++i) {
            const int len = lengths[i];
            if (!len) continue;
            const int pos = next[len] - FirstCode[len] + FirstSymbol[len];
            Size[pos] = (u8)len;
            Value[pos] = (u16)i;
            if (len <= FastBits) {
                const u16 entry = (u16)((len << 9) | i);
                for (u32 j = Reverse((u32)next[len], len); j < FastSize; j += 1u << len) Fast[j] = entry;
            }
            ++next[len];
        }
        return true;
    }
};

// LSB-first bit reader over a byte range. Reading past the end yields zero
// bits and counts them, so a truncated stream is detected (Overran) without a
// bounds check on every bit.
struct BitReader {
    const u8* P;
    const u8* End;
    u64    Buf = 0;
    int    Count = 0;       // valid bits in Buf
    size_t Overrun = 0;     // zero bytes appended past the end

    void Refill() {
        if (End - P >= 8) {
            // Branchless refill: load 8 bytes, keep the whole bytes that fit.
            // Bits above Count are either zero or the same upcoming bytes, so
            // OR-ing them again is harmless.
            u64 v;
            std::memcpy(&v, P, 8);
            Buf |= v << Count;
            P += (63 - Count) >> 3;
            Count |= 56;
        } else {
            while (Count <= 56) {
                u64 byte = 0;
                if (P < End) byte = *P++;
                else ++Overrun;
                Buf |= byte << Count;
                Count += 8;
            }
        }
    }
    u32 Bits(int n) {   // n <= 32
        if (Count < n) Refill();
        const u32 v = (u32)(Buf & ((u64(1) << n) - 1));
        Buf >>= n;
        Count -= n;
        return v;
    }
    void Consume(int n) { Buf >>= n; Count -= n; }
    bool Overran() const { return Overrun * 8 > (size_t)Count; }   // used bits that were not in the input
    // Drops the bits up to the next byte boundary and returns the position of
    // the first unread input byte, or nullptr if the reader used fake bytes.
    const u8* AlignedPosition() {
        Consume(Count & 7);
        const size_t buffered = (size_t)Count / 8;
        if (Overrun > buffered) return nullptr;
        return P - (buffered - Overrun);
    }
    void Reset(const u8* p) { P = p; Buf = 0; Count = 0; Overrun = 0; }
};

LAPIS_INFLATE_INLINE int Decode(BitReader& br, const Huffman& h) {
    if (br.Count < 16) br.Refill();
    const u32 fast = h.Fast[br.Buf & (FastSize - 1)];
    if (fast) {
        br.Consume((int)(fast >> 9));
        return (int)(fast & 511);
    }
    const u32 k = Reverse((u32)(br.Buf & 0xFFFF), 16);
    int len = FastBits + 1;
    while (k >= h.MaxCode[len]) ++len;
    if (len >= 16) return -1;   // no code matches (incomplete code / corrupt data)
    const int pos = (int)(k >> (16 - len)) - h.FirstCode[len] + h.FirstSymbol[len];
    if (pos < 0 || pos >= 288 || h.Size[pos] != len) return -1;
    br.Consume(len);
    return h.Value[pos];
}

constexpr u16 LenBase[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
constexpr u8  LenExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
constexpr u16 DistBase[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769,
                              1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
constexpr u8  DistExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

class Inflater {
public:
    Inflater(const u8* data, size_t size, std::vector<u8>& out, size_t limit)
        : m_Out(out), m_Start(out.size()), m_Pos(out.size()), m_Limit(std::max(limit, out.size())) {
        m_Br.P = data;
        m_Br.End = data + size;
    }

    Status Run(const u8* data, size_t* consumed) {
        Status status = Status::Ok;
        for (bool last = false; !last && status == Status::Ok;) {
            last = m_Br.Bits(1) != 0;
            switch (m_Br.Bits(2)) {
                case 0: status = Stored(); break;
                case 1: status = Fixed(); break;
                case 2: status = Dynamic(); break;
                default: status = Status::Corrupt; break;
            }
            if (status == Status::Ok && m_Br.Overran()) status = Status::Corrupt;
        }
        m_Out.resize(m_Pos);
        if (status != Status::Ok) return status;
        const u8* end = m_Br.AlignedPosition();
        if (!end) return Status::Corrupt;   // the last block needed bits past the input
        if (consumed) *consumed = (size_t)(end - data);
        return Status::Ok;
    }

private:
    BitReader m_Br;
    std::vector<u8>& m_Out;
    size_t m_Start, m_Pos, m_Limit;
    Huffman m_Lit, m_Dist;

    // Makes room for `n` more output bytes (geometric growth, capped at the limit).
    bool Reserve(size_t n) {
        if (n <= m_Out.size() - m_Pos) return true;
        if (n > m_Limit - m_Pos) return false;
        size_t cap = std::max(m_Out.size() * 2, m_Pos + n);
        cap = std::max(cap, size_t(4096));
        m_Out.resize(std::min(cap, m_Limit));
        return true;
    }

    Status Stored() {
        const u8* p = m_Br.AlignedPosition();
        if (!p || m_Br.End - p < 4) return Status::Corrupt;
        const u32 len = u32(p[0]) | (u32(p[1]) << 8);
        const u32 nlen = u32(p[2]) | (u32(p[3]) << 8);
        if (len != (~nlen & 0xFFFFu)) return Status::Corrupt;
        p += 4;
        if ((size_t)(m_Br.End - p) < len) return Status::Corrupt;
        if (!Reserve(len)) return Status::OutputLimit;
        if (len) std::memcpy(m_Out.data() + m_Pos, p, len);
        m_Pos += len;
        m_Br.Reset(p + len);
        return Status::Ok;
    }

    Status Fixed() {
        u8 lengths[288 + 30];
        std::memset(lengths, 8, 144);
        std::memset(lengths + 144, 9, 112);
        std::memset(lengths + 256, 7, 24);
        std::memset(lengths + 280, 8, 8);
        std::memset(lengths + 288, 5, 30);
        if (!m_Lit.Build(lengths, 288) || !m_Dist.Build(lengths + 288, 30)) return Status::Corrupt;
        return Codes();
    }

    Status Dynamic() {
        static constexpr u8 Order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
        const int hlit = (int)m_Br.Bits(5) + 257;
        const int hdist = (int)m_Br.Bits(5) + 1;
        const int hclen = (int)m_Br.Bits(4) + 4;
        if (hlit > 286 || hdist > 30) return Status::Corrupt;
        u8 codeLengths[19] = {};
        for (int i = 0; i < hclen; ++i) codeLengths[Order[i]] = (u8)m_Br.Bits(3);
        Huffman& cl = m_Lit;   // reused: the code-length code is only needed while reading the lengths
        if (!cl.Build(codeLengths, 19)) return Status::Corrupt;

        u8 lengths[286 + 30];
        const int total = hlit + hdist;
        int n = 0;
        while (n < total) {
            const int sym = Decode(m_Br, cl);
            if (sym < 0 || m_Br.Overran()) return Status::Corrupt;
            if (sym < 16) { lengths[n++] = (u8)sym; continue; }
            u8 fill = 0;
            int repeat;
            if (sym == 16) {
                if (n == 0) return Status::Corrupt;
                fill = lengths[n - 1];
                repeat = 3 + (int)m_Br.Bits(2);
            } else if (sym == 17) {
                repeat = 3 + (int)m_Br.Bits(3);
            } else {
                repeat = 11 + (int)m_Br.Bits(7);
            }
            if (repeat > total - n) return Status::Corrupt;
            std::memset(lengths + n, fill, (size_t)repeat);
            n += repeat;
        }
        if (lengths[256] == 0) return Status::Corrupt;   // no end-of-block code
        if (!m_Lit.Build(lengths, hlit) || !m_Dist.Build(lengths + hlit, hdist)) return Status::Corrupt;
        return Codes();
    }

    // The compressed data of a Huffman block: literals and (length, distance)
    // copies. The hot loop works on local copies of the reader and output
    // cursor (kept in registers) and refills the bit buffer once per symbol:
    // 48 bits cover the longest literal/length code, its extra bits, a
    // distance code and its extra bits.
    Status Codes() {
        BitReader br = m_Br;
        u8* out = m_Out.data();
        size_t pos = m_Pos, cap = m_Out.size();
        Status status = Status::Ok;
        for (;;) {
            if (br.Overrun && br.Overran()) { status = Status::Corrupt; break; }   // truncated input
            if (cap - pos < 258 && cap < m_Limit) {   // room for the longest match (or up to the limit)
                m_Pos = pos;
                Reserve(std::min<size_t>(258, m_Limit - pos));
                out = m_Out.data();
                cap = m_Out.size();
            }
            if (br.Count < 48) br.Refill();
            const int sym = Decode(br, m_Lit);
            if (sym < 256) {
                if (sym < 0) { status = Status::Corrupt; break; }
                if (pos == cap) { status = Status::OutputLimit; break; }
                out[pos++] = (u8)sym;
                continue;
            }
            if (sym == 256) break;   // end of block
            const int lsym = sym - 257;
            if (lsym >= 29) { status = Status::Corrupt; break; }
            const size_t len = LenBase[lsym] + br.Bits(LenExtra[lsym]);
            const int dsym = Decode(br, m_Dist);
            if (dsym < 0 || dsym >= 30) { status = Status::Corrupt; break; }
            const size_t dist = DistBase[dsym] + br.Bits(DistExtra[dsym]);
            if (dist > pos - m_Start) { status = Status::Corrupt; break; }   // before the start of this stream
            if (len > cap - pos) { status = Status::OutputLimit; break; }
            u8* o = out + pos;
            const u8* src = o - dist;
            if (dist >= len) std::memcpy(o, src, len);
            else if (dist == 1) std::memset(o, *src, len);
            else for (size_t i = 0; i < len; ++i) o[i] = src[i];   // overlapping: repeats the last `dist` bytes
            pos += len;
        }
        m_Pos = pos;
        m_Br = br;
        return status;
    }
};

} // namespace

u32 Adler32(const u8* data, size_t size, u32 adler) {
    constexpr u32 Mod = 65521;
    constexpr size_t Block = 5552;   // largest n with 255n(n+1)/2 + (n+1)(Mod-1) < 2^32
    u32 a = adler & 0xFFFF, b = adler >> 16;
    while (size > 0) {
        size_t n = std::min(size, Block);
        size -= n;
        for (; n >= 8; n -= 8, data += 8) {
            a += data[0]; b += a; a += data[1]; b += a; a += data[2]; b += a; a += data[3]; b += a;
            a += data[4]; b += a; a += data[5]; b += a; a += data[6]; b += a; a += data[7]; b += a;
        }
        for (; n > 0; --n) { a += *data++; b += a; }
        a %= Mod;
        b %= Mod;
    }
    return (b << 16) | a;
}

Status Deflate(const u8* data, size_t size, std::vector<u8>& out, size_t limit, size_t* consumed) {
    if (!data && size) return Status::Corrupt;
    auto inflater = std::make_unique<Inflater>(data, size, out, limit);   // ~5 KB of tables: keep them off the stack
    return inflater->Run(data, consumed);
}

Status Zlib(const u8* data, size_t size, std::vector<u8>& out, size_t limit) {
    if (!data || size < 2) return Status::Corrupt;
    const u32 cmf = data[0], flg = data[1];
    if ((cmf & 15) != 8 || (cmf >> 4) > 7) return Status::Corrupt;   // deflate, window <= 32 KB
    if ((cmf * 256 + flg) % 31 != 0) return Status::Corrupt;         // header check bits
    if (flg & 0x20) return Status::Corrupt;                          // preset dictionaries are not used by PNG
    const size_t start = out.size();
    size_t used = 0;
    const Status status = Deflate(data + 2, size - 2, out, limit, &used);
    if (status != Status::Ok) return status;
    const size_t rest = size - 2 - used;
    if (rest >= 4) {   // some writers omit the checksum; when it is there it must match
        const u8* c = data + 2 + used;
        const u32 expected = (u32(c[0]) << 24) | (u32(c[1]) << 16) | (u32(c[2]) << 8) | u32(c[3]);
        if (Adler32(out.data() + start, out.size() - start) != expected) return Status::Corrupt;
    }
    return Status::Ok;
}

} // namespace Lapis::Inflate
