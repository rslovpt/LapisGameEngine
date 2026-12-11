#pragma once
// Batched 2D renderer for UI: anti-aliased (rounded) rectangles, outlines,
// soft shadows and signed-distance-field text, all in one draw call.
//
// Coordinates are logical UI units (origin top-left). A UI scale (e.g. the
// monitor's DPI scale, 1.5 at 150%) maps them to pixels, so the UI keeps its
// size and stays sharp on high-DPI screens.

#include <string_view>
#include <vector>

#include "Lapis/Core/Base.h"
#include "Lapis/Math/Math.h"
#include "Lapis/RHI/RHI.h"
#include "Lapis/UI/Icons.h"

namespace Lapis {


// Font indices for UIRenderer::Text.
namespace Font {
    constexpr int UI = 0, Code = 1, Bold = 2;
}

class UIRenderer : NonCopyable {
public:
    UIRenderer();
    ~UIRenderer();

    bool Init(RHI::Device& device);
    void Shutdown();
    bool IsInitialized() const { return (bool)m_FontTexture; }

    // width/height in pixels; scale = pixels per UI unit.
    void Begin(u32 width, u32 height, float scale = 1.0f);
    void End(u32 targetFBO);

    void Rect(float x, float y, float w, float h, const Vec4& color, float radius = 0.0f);
    void RectOutline(float x, float y, float w, float h, const Vec4& color, float thickness = 1.0f, float radius = 0.0f);
    void Shadow(float x, float y, float w, float h, float radius, float softness, const Vec4& color);
    void Circle(float cx, float cy, float radius, const Vec4& color) { Rect(cx - radius, cy - radius, 2 * radius, 2 * radius, color, radius); }
    // Anti-aliased line segment of any angle.
    void Line(float x0, float y0, float x1, float y1, float thickness, const Vec4& color);

    // Editor icons (Lapis/UI/Icons.h), drawn size x size, multiplied by tint.
    void IconImage(Icon icon, float x, float y, float size, const Vec4& tint = Vec4(1.0f));

    // Clipping: everything drawn until PopClip is cut to the rectangle
    // (intersected with the enclosing clip). Logical UI units.
    void PushClip(float x, float y, float w, float h);
    void PopClip();
    Vec4 CurrentClip() const;      // x, y, w, h in logical units

    // Default font size is 1.0 = 13.3 UI units. y is the top of the line.
    // Returns the x position after the text.
    // font: Font::UI (Roboto), Font::Code (monospace) or Font::Bold.
    float Text(float x, float y, std::string_view text, const Vec4& color, float scale = 1.0f, int font = 0);
    float TextWidth(std::string_view text, float scale = 1.0f, int font = 0) const;
    float LineHeight(float scale = 1.0f, int font = 0) const;

    // Reserve a filled rounded rect whose geometry is only known later
    // (e.g. a popup background sized after its items were laid out).
    size_t ReserveRect();
    void   SetRect(size_t handle, float x, float y, float w, float h, const Vec4& color, float radius = 0.0f);
    size_t ReserveShadow() { return ReserveRect(); }
    void   SetShadow(size_t handle, float x, float y, float w, float h, float radius, float softness, const Vec4& color);

    float GetWidth() const { return m_LogicalW; }   // logical units
    float GetHeight() const { return m_LogicalH; }
    float GetScale() const { return m_Scale; }

private:
    struct UIVertex {
        float X, Y, U, V;
        float R, G, B, A;
        float LocalX, LocalY, RectW, RectH;   // pixel position inside the rect + rect size (pixels)
        float Radius, Mode, Param, Pad;       // Mode: 0 text, 1 fill, 2 outline (Param = thickness), 3 shadow (Param = softness), 4 icon
        float ClipX0, ClipY0, ClipX1, ClipY1; // pixels
    };
    void Quad(size_t at, float x, float y, float w, float h, float u0, float v0, float u1, float v1,
              const Vec4& c, float mode, float radius, float param, float grow = 0.0f);

    std::vector<UIVertex> m_Vertices;
    RHI::Device*        m_Device = nullptr;
    RHI::OwnedPipeline  m_Pipeline;       // GPU objects: released automatically (RAII)
    RHI::OwnedTexture   m_FontTexture;
    RHI::OwnedTexture   m_IconTexture;
    std::vector<Vec4>   m_ClipStack;      // pixels: x0, y0, x1, y1
    u32   m_Width = 1, m_Height = 1;
    float m_Scale = 1.0f, m_LogicalW = 1.0f, m_LogicalH = 1.0f;
};

} // namespace Lapis
