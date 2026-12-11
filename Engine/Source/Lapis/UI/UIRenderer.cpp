#include "Lapis/UI/UIRenderer.h"

#include <cmath>

#include <algorithm>
#include <cstring>

#include "Lapis/Core/Log.h"
#include "Lapis/UI/FontData.h"
#include "Lapis/UI/IconData.h"

namespace Lapis {

namespace {
    constexpr float FontPixels = 13.3f;   // UI units for text scale 1.0 (Roboto 10pt, like Unreal's editor)

    int Base64Value(char c) {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    }
}

UIRenderer::UIRenderer() = default;
UIRenderer::~UIRenderer() { Shutdown(); }

bool UIRenderer::Init(RHI::Device& device) {
    m_Device = &device;
    RHI::PipelineDesc pd;
    pd.Shader = "UI";
    pd.Name = "UI";
    pd.Attributes = {{0, 0, RHI::AttribFormat::Float2, 0},  {1, 0, RHI::AttribFormat::Float2, 8}, {2, 0, RHI::AttribFormat::Float4, 16},
                     {3, 0, RHI::AttribFormat::Float4, 32}, {4, 0, RHI::AttribFormat::Float4, 48},
                     {5, 0, RHI::AttribFormat::Float4, 64}};
    pd.Strides[0] = sizeof(UIVertex);
    pd.Blend = RHI::BlendMode::Alpha;
    pd.ColorFormat = RHI::Format::RGBA8;
    m_Pipeline = RHI::OwnedPipeline(device, device.CreatePipeline(pd));
    if (!m_Pipeline) return false;

    // Decode the baked SDF atlas (base64).
    std::vector<u8> pixels;
    pixels.reserve(size_t(FontData::AtlasWidth) * FontData::AtlasHeight);
    u32 acc = 0;
    int bits = 0;
    for (int line = 0; line < FontData::AtlasBase64Lines; ++line) {
        for (const char* p = FontData::AtlasBase64[line]; *p; ++p) {
            const int v = Base64Value(*p);
            if (v < 0) continue;
            acc = (acc << 6) | (u32)v;
            bits += 6;
            if (bits >= 8) { bits -= 8; pixels.push_back(u8((acc >> bits) & 0xFF)); }
        }
    }
    pixels.resize(size_t(FontData::AtlasWidth) * FontData::AtlasHeight, 0);

    RHI::TextureDesc td;
    td.Width = FontData::AtlasWidth;
    td.Height = FontData::AtlasHeight;
    td.Fmt = RHI::Format::R8;
    td.Data = pixels.data();
    td.Name = "FontAtlas";
    m_FontTexture = RHI::OwnedTexture(device, device.CreateTexture(td));

    // Icon atlas: base64 -> RLE -> RGBA.
    {
        std::vector<u8> rle;
        acc = 0;
        bits = 0;
        for (int chunk = 0; chunk < IconData::ChunkCount; ++chunk) {
            for (const char* p = IconData::Chunks[chunk]; *p; ++p) {
                const int v = Base64Value(*p);
                if (v < 0) continue;
                acc = (acc << 6) | (u32)v;
                bits += 6;
                if (bits >= 8) { bits -= 8; rle.push_back(u8((acc >> bits) & 0xFF)); }
            }
        }
        const size_t count = size_t(IconData::AtlasWidth) * IconData::AtlasHeight;
        std::vector<u8> rgba(count * 4, 0);
        size_t px = 0;
        for (size_t i = 0; i < rle.size() && px < count;) {
            if (rle[i] == 0 && i + 1 < rle.size()) { px += rle[i + 1]; i += 2; }
            else if (rle[i] == 1 && i + 4 < rle.size()) { std::memcpy(&rgba[px * 4], &rle[i + 1], 4); ++px; i += 5; }
            else break;
        }
        // Bleed colors into transparent pixels so filtered/mipmapped edges
        // don't pick up black fringes.
        const int W = IconData::AtlasWidth, H = IconData::AtlasHeight;
        for (int pass = 0; pass < 4; ++pass) {
            std::vector<u8> next = rgba;
            for (int y = 0; y < H; ++y)
                for (int x = 0; x < W; ++x) {
                    u8* d = &next[(size_t(y) * W + x) * 4];
                    if (d[3] != 0 || (d[0] | d[1] | d[2])) continue;
                    int r = 0, g = 0, b = 0, n = 0;
                    for (int dy = -1; dy <= 1; ++dy)
                        for (int dx = -1; dx <= 1; ++dx) {
                            const int nx = x + dx, ny = y + dy;
                            if ((nx / IconData::Cell) != (x / IconData::Cell) || (ny / IconData::Cell) != (y / IconData::Cell)) continue;
                            if (nx < 0 || ny < 0 || nx >= W || ny >= H) continue;
                            const u8* s = &rgba[(size_t(ny) * W + nx) * 4];
                            if (s[3] == 0 && !(s[0] | s[1] | s[2])) continue;
                            r += s[0]; g += s[1]; b += s[2]; ++n;
                        }
                    if (n) { d[0] = u8(r / n); d[1] = u8(g / n); d[2] = u8(b / n); }
                }
            rgba.swap(next);
        }
        RHI::TextureDesc id;
        id.Width = (u32)W;
        id.Height = (u32)H;
        id.Fmt = RHI::Format::RGBA8;
        id.Mipmaps = true;
        id.Data = rgba.data();
        id.Name = "IconAtlas";
        m_IconTexture = RHI::OwnedTexture(device, device.CreateTexture(id));
    }
    return true;
}

void UIRenderer::Shutdown() {
    m_FontTexture.Reset();
    m_IconTexture.Reset();
    m_Pipeline.Reset();
    m_Vertices = {};          // release the capacity too
    m_ClipStack = {};
    m_Device = nullptr;
}

void UIRenderer::Begin(u32 width, u32 height, float scale) {
    m_Width = width ? width : 1;
    m_Height = height ? height : 1;
    m_Scale = scale > 0.1f ? scale : 1.0f;
    m_LogicalW = m_Width / m_Scale;
    m_LogicalH = m_Height / m_Scale;
    m_Vertices.clear();
    m_ClipStack.clear();
}

void UIRenderer::Quad(size_t at, float x, float y, float w, float h, float u0, float v0, float u1, float v1,
                      const Vec4& c, float mode, float radius, float param, float grow) {
    // Work in pixels; `grow` enlarges the quad (shadows/AA) without moving the shape.
    const float s = m_Scale;
    const float px = x * s - grow, py = y * s - grow, pw = w * s + 2 * grow, ph = h * s + 2 * grow;
    const float rw = w * s, rh = h * s;
    const Vec4 clip = m_ClipStack.empty() ? Vec4(-1e9f, -1e9f, 1e9f, 1e9f) : m_ClipStack.back();
    auto v = [&](float qx, float qy, float u, float vv) {
        return UIVertex{qx, qy, u, vv, c.x, c.y, c.z, c.w, qx - x * s, qy - y * s, rw, rh, radius * s, mode, param * s, 0,
                        clip.x, clip.y, clip.z, clip.w};
    };
    const UIVertex q[6] = {v(px, py, u0, v0), v(px + pw, py, u1, v0), v(px + pw, py + ph, u1, v1),
                           v(px, py, u0, v0), v(px + pw, py + ph, u1, v1), v(px, py + ph, u0, v1)};
    if (at == size_t(-1)) m_Vertices.insert(m_Vertices.end(), q, q + 6);
    else std::memcpy(&m_Vertices[at], q, sizeof(q));
}

namespace {
    void WhiteUV(float& u, float& v) {
        u = (FontData::WhiteX + 0.5f) / FontData::AtlasWidth;
        v = (FontData::WhiteY + 0.5f) / FontData::AtlasHeight;
    }
}

void UIRenderer::Rect(float x, float y, float w, float h, const Vec4& color, float radius) {
    float u, v; WhiteUV(u, v);
    Quad(size_t(-1), x, y, w, h, u, v, u, v, color, 1.0f, radius, 0.0f);
}

void UIRenderer::RectOutline(float x, float y, float w, float h, const Vec4& color, float thickness, float radius) {
    float u, v; WhiteUV(u, v);
    Quad(size_t(-1), x, y, w, h, u, v, u, v, color, 2.0f, radius, thickness);
}

void UIRenderer::Shadow(float x, float y, float w, float h, float radius, float softness, const Vec4& color) {
    float u, v; WhiteUV(u, v);
    Quad(size_t(-1), x, y, w, h, u, v, u, v, color, 3.0f, radius, softness, softness * 2.0f * m_Scale);
}

void UIRenderer::Line(float x0, float y0, float x1, float y1, float thickness, const Vec4& c) {
    // A rotated quad around the segment. The shader's box distance runs in the
    // segment's own frame (local coordinates along / across), so the edges get
    // the same anti-aliasing as rectangles; the quad is 1 px larger for it.
    const float s = m_Scale;
    const float ax = x0 * s, ay = y0 * s;
    const float dx = (x1 - x0) * s, dy = (y1 - y0) * s;
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len < 1e-3f) return;
    const float ux = dx / len, uy = dy / len, nx = -uy, ny = ux;
    const float t = std::max(thickness * s, 0.5f), grow = 1.0f;
    float u, v; WhiteUV(u, v);
    const Vec4 clip = m_ClipStack.empty() ? Vec4(-1e9f, -1e9f, 1e9f, 1e9f) : m_ClipStack.back();
    auto vert = [&](float along, float across) {   // along: 0..len, across: -t/2..t/2 (plus grow)
        return UIVertex{ax + ux * along + nx * across, ay + uy * along + ny * across, u, v, c.x, c.y, c.z, c.w,
                        along, across + t * 0.5f, len, t, 0.0f, 1.0f, 0.0f, 0.0f, clip.x, clip.y, clip.z, clip.w};
    };
    const float a0 = -grow, a1 = len + grow, c0 = -t * 0.5f - grow, c1 = t * 0.5f + grow;
    const UIVertex q[6] = {vert(a0, c0), vert(a1, c0), vert(a1, c1), vert(a0, c0), vert(a1, c1), vert(a0, c1)};
    m_Vertices.insert(m_Vertices.end(), q, q + 6);
}

void UIRenderer::IconImage(Icon icon, float x, float y, float size, const Vec4& tint) {
    const int i = (int)icon;
    if (i < 0 || i >= (int)Icon::Count) return;
    const float cw = (float)IconData::Cell / IconData::AtlasWidth, ch = (float)IconData::Cell / IconData::AtlasHeight;
    const float u0 = (i % IconData::Columns) * cw, v0 = static_cast<float>(i / IconData::Columns) * ch;   // row of the icon
    Quad(size_t(-1), x, y, size, size, u0, v0, u0 + cw, v0 + ch, tint, 4.0f, 0.0f, 0.0f);
}

void UIRenderer::PushClip(float x, float y, float w, float h) {
    Vec4 c(x * m_Scale, y * m_Scale, (x + w) * m_Scale, (y + h) * m_Scale);
    if (!m_ClipStack.empty()) {
        const Vec4& p = m_ClipStack.back();
        c = Vec4(std::max(c.x, p.x), std::max(c.y, p.y), std::min(c.z, p.z), std::min(c.w, p.w));
    }
    m_ClipStack.push_back(c);
}

void UIRenderer::PopClip() { if (!m_ClipStack.empty()) m_ClipStack.pop_back(); }

Vec4 UIRenderer::CurrentClip() const {
    if (m_ClipStack.empty()) return {0, 0, m_LogicalW, m_LogicalH};
    const Vec4& c = m_ClipStack.back();
    return {c.x / m_Scale, c.y / m_Scale, (c.z - c.x) / m_Scale, (c.w - c.y) / m_Scale};
}

size_t UIRenderer::ReserveRect() {
    const size_t at = m_Vertices.size();
    m_Vertices.resize(at + 6, UIVertex{});
    return at;
}

void UIRenderer::SetRect(size_t handle, float x, float y, float w, float h, const Vec4& color, float radius) {
    if (handle + 6 > m_Vertices.size()) return;
    float u, v; WhiteUV(u, v);
    Quad(handle, x, y, w, h, u, v, u, v, color, 1.0f, radius, 0.0f);
}

void UIRenderer::SetShadow(size_t handle, float x, float y, float w, float h, float radius, float softness, const Vec4& color) {
    if (handle + 6 > m_Vertices.size()) return;
    float u, v; WhiteUV(u, v);
    Quad(handle, x, y, w, h, u, v, u, v, color, 3.0f, radius, softness, softness * 2.0f * m_Scale);
}

float UIRenderer::Text(float x, float y, std::string_view text, const Vec4& color, float scale, int font) {
    font = Clamp(font, 0, FontData::FontCount - 1);
    const float k = scale * FontPixels / FontData::BaseSize;   // UI units per base pixel
    const float startX = x;
    for (char ch : text) {
        if (ch == '\n') { x = startX; y += LineHeight(scale, font); continue; }
        if (ch < 32 || ch > 126) ch = '?';
        const FontData::Glyph& g = FontData::Glyphs[font][ch - 32];
        if (g.W > 0 && g.H > 0) {
            const float u0 = float(g.X) / FontData::AtlasWidth, v0 = float(g.Y) / FontData::AtlasHeight;
            const float u1 = float(g.X + g.W) / FontData::AtlasWidth, v1 = float(g.Y + g.H) / FontData::AtlasHeight;
            Quad(size_t(-1), x + g.OffX * k, y + g.OffY * k, g.W * k, g.H * k, u0, v0, u1, v1, color, 0.0f, 0.0f, 0.0f);
        }
        x += g.Advance * k;
    }
    return x;
}

float UIRenderer::TextWidth(std::string_view text, float scale, int font) const {
    font = Clamp(font, 0, FontData::FontCount - 1);
    const float k = scale * FontPixels / FontData::BaseSize;
    float w = 0, best = 0;
    for (char ch : text) {
        if (ch == '\n') { best = std::max(best, w); w = 0; continue; }
        if (ch < 32 || ch > 126) ch = '?';
        w += FontData::Glyphs[font][ch - 32].Advance * k;
    }
    return std::max(best, w);
}

float UIRenderer::LineHeight(float scale, int font) const {
    return FontData::LineHeight[Clamp(font, 0, FontData::FontCount - 1)] * scale * FontPixels / FontData::BaseSize;
}

void UIRenderer::End(u32 /*targetFBO*/) {
    if (m_Vertices.empty() || !m_Pipeline) return;
    // Draws on top of the frame in the window (no clear).
    m_Device->BeginPass({});
    m_Device->SetPipeline(m_Pipeline);
    const Vec4 screen((float)m_Width, (float)m_Height, 0.0f, 0.0f);
    m_Device->SetConstants(0, &screen, sizeof(screen));
    m_Device->SetTexture(0, m_FontTexture, RHI::Sampler::LinearClamp);
    m_Device->SetTexture(1, m_IconTexture, RHI::Sampler::LinearClamp);
    m_Device->SetVertexBuffer(0, m_Device->Transient(m_Vertices.data(), m_Vertices.size() * sizeof(UIVertex), sizeof(UIVertex)));
    m_Device->Draw((u32)m_Vertices.size());
    m_Device->EndPass();
}

} // namespace Lapis
