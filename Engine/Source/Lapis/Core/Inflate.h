#pragma once
// DEFLATE (RFC 1951) and zlib (RFC 1950) decompression without dependencies.
// Used by the PNG decoder. Written for untrusted input: every read is bounds
// checked, truncated or malformed streams fail cleanly, and the output never
// grows past the caller's limit (a few bytes of a "zip bomb" cannot allocate
// gigabytes).

#include <cstddef>
#include <vector>

#include "Lapis/Core/Base.h"

namespace Lapis::Inflate {

enum class Status : u8 {
    Ok,            // the whole stream was decoded (and its checksum matched)
    Corrupt,       // malformed, truncated, or the checksum did not match
    OutputLimit,   // the stream would produce more than `limit` bytes
};

// Decompresses a zlib stream (2-byte header, DEFLATE data, Adler-32) and
// appends the bytes to `out`. `limit` caps out.size() after decoding.
Status Zlib(const u8* data, size_t size, std::vector<u8>& out, size_t limit);

// Decompresses raw DEFLATE data. `consumed` (optional) receives the number of
// input bytes the stream used (the final partial byte included).
Status Deflate(const u8* data, size_t size, std::vector<u8>& out, size_t limit, size_t* consumed = nullptr);

// Adler-32 checksum (zlib), exposed for tests.
u32 Adler32(const u8* data, size_t size, u32 adler = 1);

} // namespace Lapis::Inflate
