#pragma once
// Dependency-free image IO. Decoders: PNG (every color type / bit depth,
// palettes, transparency, interlacing), JPEG (baseline + progressive, any
// chroma subsampling, restart markers, CMYK), TGA (uncompressed + RLE) and
// BMP (24/32-bit). Output is always RGBA8 with bottom-up rows (OpenGL order).
// Every decoder treats its input as untrusted: malformed files fail cleanly.

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "Lapis/Renderer/Texture.h"

namespace Lapis::ImageLoader {

// Larger images are rejected (GPUs top out at 16384 x 16384 textures).
constexpr u32 MaxImageDimension = 16384;
constexpr u64 MaxImagePixels = u64(1) << 27;   // 128 M pixels (512 MB as RGBA8)

std::optional<Image> Load(const std::string& path);   // format from the file contents (TGA: extension)

// Detects the format from the first bytes: PNG, JPEG or BMP (TGA has no
// signature: use LoadTGA). `error` (optional) receives the reason on failure.
std::optional<Image> Decode(const u8* data, size_t size, std::string* error = nullptr);

std::optional<Image> LoadPNG(const u8* data, size_t size, std::string* error = nullptr);
std::optional<Image> LoadJPEG(const u8* data, size_t size, std::string* error = nullptr);
std::optional<Image> LoadTGA(const std::vector<u8>& bytes);
std::optional<Image> LoadBMP(const std::vector<u8>& bytes);

// True for file extensions Load() understands (".png", ".jpg", ...; lower case).
bool IsImageExtension(const std::string& extension);

// Writes a 24-bit BMP (bottom-up RGBA8 input). Used for screenshots.
bool WriteBMP(const std::string& path, u32 width, u32 height, const std::vector<u8>& rgba);
std::vector<u8> EncodeBMP(u32 width, u32 height, const std::vector<u8>& rgba);

} // namespace Lapis::ImageLoader
