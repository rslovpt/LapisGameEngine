// UIContext: editor-grade widgets - icon / ribbon buttons, text and number
// fields, combo boxes, checkboxes, splitters, popups, modal dialogs, docked
// panels and tooltips.

#include "Lapis/UI/UIContext.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "Lapis/Platform/Input.h"

namespace Lapis {

namespace {
    std::string FormatNumber(const char* format, float value) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), format, (double)value);
        std::string s = buf;
        if (s == "-0" || s == "-0.0" || s == "-0.00" || s == "-0.000") s.erase(0, 1);
        return s;
    }

    bool IsNumberChar(u32 c) { return (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '+' || c == 'e' || c == 'E'; }
}

// =============================================================================
// Buttons
// =============================================================================
bool UIContext::IconButton(Icon icon, float x, float y, float size, bool active, const std::string& tooltip, bool enabled) {
    const Rect r{x, y, size, size};
    const bool hovered = enabled && Hovered(r);
    m_LastHovered = hovered;
    if (active) m_R.Rect(x, y, size, size, {Style.Selection.x, Style.Selection.y, Style.Selection.z, 0.55f}, Style.Rounding);
    else if (hovered) m_R.Rect(x, y, size, size, m_MouseDown ? Style.Button : Style.HoverFill, Style.Rounding);
    const float pad = std::max(2.0f, size * 0.14f);
    m_R.IconImage(icon, x + pad, y + pad, size - 2 * pad, enabled ? Vec4(1.0f) : Vec4(1, 1, 1, 0.35f));
    if (hovered && !tooltip.empty()) { m_HoverKey = tooltip; Tooltip(tooltip); }
    return hovered && m_MousePressed;
}

bool UIContext::RibbonButton(Icon icon, const std::string& label, float x, float y, float w, float h, bool active,
                             const std::string& tooltip, bool enabled) {
    const Rect r{x, y, w, h};
    const bool hovered = enabled && Hovered(r);
    m_LastHovered = hovered;
    if (active) {
        m_R.Rect(x, y, w, h, {Style.Selection.x, Style.Selection.y, Style.Selection.z, 0.45f}, Style.Rounding);
        m_R.RectOutline(x, y, w, h, Style.Selection, 1.0f, Style.Rounding);
    } else if (hovered) {
        m_R.Rect(x, y, w, h, m_MouseDown ? Style.Button : Style.HoverFill, Style.Rounding);
    }
    const float labelScale = 0.82f;
    const float lh = m_R.LineHeight(labelScale);
    const float iconSize = std::min(w - 8.0f, h - lh - 10.0f);
    const Vec4 tint = enabled ? Vec4(1.0f) : Vec4(1, 1, 1, 0.35f);
    m_R.IconImage(icon, x + (w - iconSize) * 0.5f, y + 4, iconSize, tint);
    const float tw = m_R.TextWidth(label, labelScale);
    m_R.Text(x + (w - tw) * 0.5f, y + h - lh - 3, label, enabled ? Style.Text : Style.TextDim, labelScale);
    if (hovered && !tooltip.empty()) { m_HoverKey = tooltip; Tooltip(tooltip); }
    return hovered && m_MousePressed;
}

void UIContext::SetFocus(const std::string& id, const std::string& text) {
    if (m_FocusID && m_FocusID != FieldID(id)) { m_PendingCommitID = m_FocusID; m_PendingCommit = m_EditBuffer; }
    m_FocusID = FieldID(id);
    m_FocusSeen = true;
    m_EditBuffer = text;
    m_SelAnchor = 0;
    m_Caret = (int)text.size();
    m_EditScroll = 0.0f;
}

void UIContext::BeginOverlay(float x, float y, float w, float h) {
    m_BuildingPopup = true;
    m_PopupRects.push_back({x, y, w, h});
    m_R.Shadow(x + 2, y + 4, w, h, Style.PopupRounding, 10.0f, Style.ShadowColor);
    m_R.Rect(x, y, w, h, Style.Popup, Style.PopupRounding);
    m_R.RectOutline(x, y, w, h, Style.Border, 1.0f, Style.PopupRounding);
}

void UIContext::EndOverlay() { m_BuildingPopup = !m_MenuStack.empty(); }

void UIContext::Tooltip(const std::string& text) {
    if (!m_LastHovered || text.empty()) return;
    m_TooltipText = text;
    if (m_HoverKey.empty()) m_HoverKey = text;
}

// =============================================================================
// Text field
// =============================================================================
bool UIContext::InputText(const std::string& id, std::string& value, float x, float y, float w, float h,
                          const std::string& placeholder, u32 flags) {
    const u64 fid = FieldID(id);
    const Rect r{x, y, w, h};
    bool result = false;

    // Focus moved to another field before this one was drawn: apply its edit now.
    if (m_PendingCommitID == fid) {
        m_PendingCommitID = 0;
        if (value != m_PendingCommit) { value = m_PendingCommit; result = true; }
    }

    const bool hovered = Hovered(r);
    m_LastHovered = hovered;
    bool focused = m_FocusID == fid;
    const float textX = x + 6.0f;
    const float textY = y + (h - m_R.LineHeight()) * 0.5f;

    auto caretAt = [&](float mouseX) {
        const float local = mouseX - textX + m_EditScroll;
        int best = 0;
        float bestDist = 1e9f;
        for (int i = 0; i <= (int)m_EditBuffer.size(); ++i) {
            const float d = std::fabs(m_R.TextWidth(std::string_view(m_EditBuffer).substr(0, (size_t)i)) - local);
            if (d < bestDist) { bestDist = d; best = i; }
        }
        return best;
    };

    if (!focused && hovered && m_MousePressed) {
        if (m_FocusID) { m_PendingCommitID = m_FocusID; m_PendingCommit = m_EditBuffer; }
        m_FocusID = fid;
        focused = true;
        m_ItemActivated = true;
        m_EditBuffer = value;
        m_EditScroll = 0.0f;
        if (flags & InputSelectAll) { m_SelAnchor = 0; m_Caret = (int)m_EditBuffer.size(); }
        else { m_Caret = m_SelAnchor = caretAt(m_Mouse.x); }
    } else if (focused && m_MousePressed) {
        if (!hovered) {   // clicked elsewhere: commit
            if (value != m_EditBuffer) { value = m_EditBuffer; result = true; }
            m_FocusID = 0;
            focused = false;
        } else if (m_DoubleClick) {
            m_SelAnchor = 0;
            m_Caret = (int)m_EditBuffer.size();
        } else {
            m_Caret = caretAt(m_Mouse.x);
            if (!Input::IsKeyDown(Key::Shift)) m_SelAnchor = m_Caret;
        }
    } else if (focused && m_MouseDown && hovered && !m_DoubleClick) {
        m_Caret = caretAt(m_Mouse.x);   // drag-select
    }

    if (focused) {
        m_FocusSeen = true;
        const std::string before = m_EditBuffer;
        auto hasSel = [&] { return m_Caret != m_SelAnchor; };
        auto deleteSel = [&] {
            const int a = std::min(m_Caret, m_SelAnchor), b = std::max(m_Caret, m_SelAnchor);
            m_EditBuffer.erase((size_t)a, (size_t)(b - a));
            m_Caret = m_SelAnchor = a;
        };
        auto insert = [&](const std::string& text) {
            if (hasSel()) deleteSel();
            std::string clean;
            for (char c : text) {
                const unsigned char uc = (unsigned char)c;
                if (uc < 32 || uc > 126) continue;   // the UI font is ASCII
                if ((flags & InputNumeric) && !IsNumberChar(uc)) continue;
                clean += c;
            }
            m_EditBuffer.insert((size_t)m_Caret, clean);
            m_Caret += (int)clean.size();
            m_SelAnchor = m_Caret;
        };
        bool commit = false, cancel = false;
        for (const Input::TextEvent& ev : Input::GetTextEvents()) {
            const bool ctrl = ev.Ctrl && !ev.Alt;
            if (ev.Char) {
                if (ctrl) continue;
                if (ev.Char < 127) insert(std::string(1, (char)ev.Char));
                continue;
            }
            const int len = (int)m_EditBuffer.size();
            auto move = [&](int to) { m_Caret = Clamp(to, 0, len); if (!ev.Shift) m_SelAnchor = m_Caret; };
            switch (ev.KeyCode) {
                case Key::Backspace:
                    if (hasSel()) deleteSel();
                    else if (m_Caret > 0) { m_EditBuffer.erase((size_t)m_Caret - 1, 1); m_SelAnchor = --m_Caret; }
                    break;
                case Key::Delete:
                    if (hasSel()) deleteSel();
                    else if (m_Caret < len) m_EditBuffer.erase((size_t)m_Caret, 1);
                    break;
                case Key::Left:
                    if (hasSel() && !ev.Shift) { m_Caret = m_SelAnchor = std::min(m_Caret, m_SelAnchor); break; }
                    move(m_Caret - 1);
                    break;
                case Key::Right:
                    if (hasSel() && !ev.Shift) { m_Caret = m_SelAnchor = std::max(m_Caret, m_SelAnchor); break; }
                    move(m_Caret + 1);
                    break;
                case Key::Home: move(0); break;
                case Key::End: move(len); break;
                case Key::Enter: commit = true; break;
                case Key::Tab: commit = true; break;
                case Key::Escape: cancel = true; break;
                case Key::A: if (ctrl) { m_SelAnchor = 0; m_Caret = len; } break;
                case Key::C:
                case Key::X:
                    if (ctrl && hasSel() && SetClipboard) {
                        const int a = std::min(m_Caret, m_SelAnchor), b = std::max(m_Caret, m_SelAnchor);
                        SetClipboard(m_EditBuffer.substr((size_t)a, (size_t)(b - a)));
                        if (ev.KeyCode == Key::X) deleteSel();
                    }
                    break;
                case Key::V: if (ctrl && GetClipboard) insert(GetClipboard()); break;
                default: break;
            }
            if (commit || cancel) break;
        }
        if ((flags & InputLive) && m_EditBuffer != before) { value = m_EditBuffer; result = true; }
        if (commit) {
            value = m_EditBuffer;
            result = true;
            m_FocusID = 0;
            focused = false;
        } else if (cancel) {
            m_FocusID = 0;
            focused = false;
        }
    }

    // ---- draw ----
    m_R.Rect(x, y, w, h, Style.Field, Style.Rounding);
    m_R.RectOutline(x, y, w, h, focused ? Style.Accent : hovered ? Style.FieldBorder * 1.25f : Style.FieldBorder, 1.0f, Style.Rounding);
    m_R.PushClip(x + 2, y + 1, w - 4, h - 2);
    if (focused) {
        const float caretX = m_R.TextWidth(std::string_view(m_EditBuffer).substr(0, (size_t)m_Caret));
        const float view = w - 12.0f;
        if (caretX - m_EditScroll > view) m_EditScroll = caretX - view;
        if (caretX - m_EditScroll < 0) m_EditScroll = caretX;
        m_EditScroll = std::max(0.0f, m_EditScroll);
        if (m_Caret != m_SelAnchor) {
            const int a = std::min(m_Caret, m_SelAnchor), b = std::max(m_Caret, m_SelAnchor);
            const float ax = m_R.TextWidth(std::string_view(m_EditBuffer).substr(0, (size_t)a));
            const float bx = m_R.TextWidth(std::string_view(m_EditBuffer).substr(0, (size_t)b));
            m_R.Rect(textX + ax - m_EditScroll, y + 3, bx - ax, h - 6, {Style.Selection.x, Style.Selection.y, Style.Selection.z, 0.7f}, 2);
        }
        m_R.Text(textX - m_EditScroll, textY, m_EditBuffer, Style.Text);
        if (std::fmod(m_Clock, 1.0) < 0.6) m_R.Rect(textX + caretX - m_EditScroll, y + 4, 1.5f, h - 8, Style.Text);
    } else if (value.empty()) {
        m_R.Text(textX, textY, placeholder, Style.TextDim);
    } else {
        m_R.Text(textX, textY, value, Style.Text);
    }
    m_R.PopClip();
    return result;
}

// =============================================================================
// Number field (drag or type)
// =============================================================================
bool UIContext::DragFloat(const std::string& id, float& value, float x, float y, float w, float h, float speed,
                          const char* format, const Vec4* accent, float min, float max) {
    const u64 fid = FieldID(id);
    const float tag = accent ? 14.0f : 0.0f;

    if (accent) {
        m_R.Rect(x, y, tag + Style.Rounding, h, *accent * Vec4(1, 1, 1, 0.9f), Style.Rounding);
        const char* axis = id.empty() ? "" : &id.back();
        m_R.Text(x + (tag - m_R.TextWidth(axis, 0.8f)) * 0.5f, y + (h - m_R.LineHeight(0.8f)) * 0.5f, axis, {1, 1, 1, 0.95f}, 0.8f);
    }
    const float fx = x + tag, fw = w - tag;

    // Typing mode.
    if (m_FocusID == fid || m_PendingCommitID == fid) {
        std::string text = FormatNumber(format, value);
        if (InputText(id, text, fx, y, fw, h, "", InputNumeric | InputSelectAll)) {
            char* end = nullptr;
            const float v = std::strtof(text.c_str(), &end);
            if (end != text.c_str() && std::isfinite(v)) {
                const float c = Clamp(v, min, max);
                if (c != value) { value = c; return true; }
            }
        }
        return false;
    }

    const Rect r{fx, y, fw, h};
    const bool hovered = Hovered(r);
    m_LastHovered = hovered;
    if (hovered && m_MousePressed && m_DragID == 0) {
        if (m_FocusID) { m_PendingCommitID = m_FocusID; m_PendingCommit = m_EditBuffer; m_FocusID = 0; }
        m_DragID = fid;
        m_DragStart = m_Mouse;
        m_DragStartValue = value;
        m_DragMoved = false;
        m_ItemActivated = true;
    }
    bool changed = false;
    if (m_DragID == fid) {
        if (m_MouseDown) {
            const float dx = m_Mouse.x - m_DragStart.x;
            if (std::fabs(dx) > 3.0f) m_DragMoved = true;
            if (m_DragMoved) {
                const float mul = Input::IsKeyDown(Key::Shift) ? 0.1f : Input::IsKeyDown(Key::Alt) ? 10.0f : 1.0f;
                const float v = Clamp(m_DragStartValue + dx * speed * mul, min, max);
                if (v != value) { value = v; changed = true; }
            }
        } else {
            if (!m_DragMoved) {   // plain click: type a value
                m_FocusID = fid;
                m_FocusSeen = true;
                m_EditBuffer = FormatNumber(format, value);
                m_SelAnchor = 0;
                m_Caret = (int)m_EditBuffer.size();
                m_EditScroll = 0.0f;
            }
            m_DragID = 0;
        }
    }
    const bool active = m_DragID == fid;
    m_R.Rect(fx, y, fw, h, active ? Style.Button : Style.Field, Style.Rounding);
    m_R.RectOutline(fx, y, fw, h, hovered || active ? Style.FieldBorder * 1.25f : Style.FieldBorder, 1.0f, Style.Rounding);
    const std::string text = FormatNumber(format, value);
    m_R.PushClip(fx + 2, y, fw - 4, h);
    m_R.Text(fx + 6, y + (h - m_R.LineHeight()) * 0.5f, text, Style.Text);
    m_R.PopClip();
    return changed;
}

// =============================================================================
// Combo box
// =============================================================================
bool UIContext::Combo(const std::string& id, int& current, const std::vector<std::string>& options, float x, float y, float w, float h) {
    const u64 fid = FieldID(id);
    bool changed = false;
    if (m_ComboResultID == fid) {
        m_ComboResultID = 0;
        if (m_ComboResult >= 0 && m_ComboResult < (int)options.size() && m_ComboResult != current) { current = m_ComboResult; changed = true; }
    }
    const Rect r{x, y, w, h};
    const bool hovered = Hovered(r);
    m_LastHovered = hovered;
    const bool open = m_Combo.ID == fid;
    m_R.Rect(x, y, w, h, open ? Style.Button : Style.Field, Style.Rounding);
    m_R.RectOutline(x, y, w, h, open ? Style.Accent : hovered ? Style.FieldBorder * 1.25f : Style.FieldBorder, 1.0f, Style.Rounding);
    const std::string text = current >= 0 && current < (int)options.size() ? options[current] : std::string();
    m_R.PushClip(x + 2, y, w - h - 2, h);
    m_R.Text(x + 6, y + (h - m_R.LineHeight()) * 0.5f, text, Style.Text);
    m_R.PopClip();
    m_R.IconImage(Icon::ArrowDown, x + w - h + 4, y + 4, h - 8, Vec4(1.0f));
    if (hovered && m_MousePressed) {
        if (open) m_Combo.ID = 0;
        else {
            m_Combo.ID = fid;
            m_Combo.X = x; m_Combo.Y = y + h; m_Combo.W = w; m_Combo.H = h;
            m_Combo.Options = options;
            m_Combo.Current = current;
            m_Combo.Scroll = 0.0f;
            m_ComboJustOpened = true;
            m_ItemActivated = true;
            if (m_FocusID) { m_PendingCommitID = m_FocusID; m_PendingCommit = m_EditBuffer; m_FocusID = 0; }
        }
    }
    return changed;
}

void UIContext::DrawComboPopup() {
    const float rowH = 22.0f;
    const int n = (int)m_Combo.Options.size();
    float x = m_Combo.X, y = m_Combo.Y + 2;
    const float w = std::max(m_Combo.W, 80.0f);
    float h = std::min(n * rowH + 6.0f, std::max(rowH * 4, m_Height - 40.0f));
    if (y + h > m_Height - 4) {           // open upwards if there's no room below
        const float above = m_Combo.Y - m_Combo.H - 2 - h;
        if (above >= 4) y = above; else { y = 4; h = std::min(h, m_Height - 8); }
    }
    x = Clamp(x, 0.0f, std::max(0.0f, m_Width - w));
    const Rect popup{x, y, w, h};
    const float content = n * rowH + 6.0f;
    const float maxScroll = std::max(0.0f, content - h);
    m_BuildingPopup = true;
    if (popup.Contains(m_Mouse)) m_Combo.Scroll = Clamp(m_Combo.Scroll - Input::GetScrollDelta() * rowH * 3, 0.0f, maxScroll);

    m_R.Shadow(x + 2, y + 4, w, h, Style.PopupRounding, 10.0f, Style.ShadowColor);
    m_R.Rect(x, y, w, h, Style.Popup, Style.PopupRounding);
    m_R.RectOutline(x, y, w, h, Style.Border, 1.0f, Style.PopupRounding);
    m_R.PushClip(x, y + 2, w, h - 4);
    int picked = -1;
    for (int i = 0; i < n; ++i) {
        const float ry = y + 3 + i * rowH - m_Combo.Scroll;
        if (ry + rowH < y || ry > y + h) continue;
        const Rect row{x + 3, ry, w - 6, rowH};
        const bool hov = row.Contains(m_Mouse) && popup.Contains(m_Mouse);
        if (hov) m_R.Rect(row.X, row.Y, row.W, row.H, Style.Hover, Style.Rounding);
        else if (i == m_Combo.Current) m_R.Rect(row.X, row.Y, row.W, row.H, Style.HoverFill, Style.Rounding);
        if (i == m_Combo.Current) m_R.IconImage(Icon::Check, row.X + 4, row.Y + 4, rowH - 8);
        m_R.Text(row.X + 24, row.Y + (rowH - m_R.LineHeight()) * 0.5f, m_Combo.Options[i], Style.Text);
        if (hov && m_MousePressed) picked = i;
    }
    m_R.PopClip();
    if (maxScroll > 0.0f) {
        const float thumb = std::max(20.0f, h * h / content);
        m_R.Rect(x + w - 6, y + (h - thumb) * (m_Combo.Scroll / maxScroll), 4, thumb, Style.TextDim, 2);
    }
    m_PopupRects.push_back(popup);
    m_BuildingPopup = false;

    if (picked >= 0) {
        m_ComboResultID = m_Combo.ID;
        m_ComboResult = picked;
        m_Combo.ID = 0;
    } else if ((m_MousePressed && !popup.Contains(m_Mouse) && !m_ComboJustOpened) || Input::WasKeyPressed(Key::Escape)) {
        m_Combo.ID = 0;
    }
    m_ComboJustOpened = false;
}

bool UIContext::CheckboxAt(const std::string& id, bool& value, float x, float y, float size) {
    (void)id;
    const Rect r{x, y, size, size};
    const bool hovered = Hovered(r);
    m_LastHovered = hovered;
    m_R.Rect(x, y, size, size, value ? Style.Selection : Style.Field, Style.Rounding);
    m_R.RectOutline(x, y, size, size, value ? Style.Selection : hovered ? Style.FieldBorder * 1.3f : Style.FieldBorder, 1.0f, Style.Rounding);
    if (value) m_R.IconImage(Icon::Check, x + 2, y + 2, size - 4);
    if (hovered && m_MousePressed) { value = !value; m_ItemActivated = true; return true; }
    return false;
}

// =============================================================================
// Splitter
// =============================================================================
bool UIContext::Splitter(const std::string& id, float& value, float x, float y, float w, float h, bool horizontalDrag, float min, float max) {
    const u64 fid = FieldID(id);
    const Rect r{x, y, w, h};
    AddHitRect(r);
    const bool hovered = Hovered(r);
    if (hovered && m_MousePressed && m_DragID == 0) {
        m_DragID = fid;
        m_DragStart = m_Mouse;
        m_DragStartValue = value;
    }
    const bool dragging = m_DragID == fid;
    if (dragging) {
        if (m_MouseDown) {
            const float delta = horizontalDrag ? m_Mouse.x - m_DragStart.x : m_Mouse.y - m_DragStart.y;
            value = Clamp(m_DragStartValue + delta, min, std::max(min, max));
        } else {
            m_DragID = 0;
        }
    }
    if (hovered || dragging) m_R.Rect(x, y, w, h, {Style.Accent.x, Style.Accent.y, Style.Accent.z, dragging ? 0.8f : 0.45f});
    return dragging;
}

// =============================================================================
// Popups and modals
// =============================================================================
void UIContext::OpenPopup(const std::string& id) {
    m_OpenPath = {"#popup:" + id};
    m_PopupAnchor = m_Mouse;
    m_MenuClickConsumed = true;
}

void UIContext::OpenPopup(const std::string& id, float x, float y) {
    OpenPopup(id);
    m_PopupAnchor = {x, y};
}

bool UIContext::BeginPopup(const std::string& id, float width) {
    if (m_OpenPath.empty() || m_OpenPath[0] != "#popup:" + id) return false;
    float x = std::min(m_PopupAnchor.x, m_Width - width - 4);
    float y = m_PopupAnchor.y;
    if (y + m_LastPopupHeight > m_Height - 4) y = std::max(4.0f, m_Height - 4 - m_LastPopupHeight);
    const size_t shadow = m_R.ReserveShadow();
    m_MenuStack.push_back({std::max(0.0f, x), y, width, y + 4, shadow, m_R.ReserveRect(), "#popup:" + id});
    m_BuildingPopup = true;
    return true;
}

bool UIContext::BeginModal(const std::string& title, float w, float h, float& outX, float& outY, Icon icon) {
    m_ModalThisFrame = true;
    m_InModal = true;
    w = std::min(w, m_Width - 20);
    h = std::min(h, m_Height - 20);
    const float x = std::floor((m_Width - w) * 0.5f), y = std::floor((m_Height - h) * 0.5f);
    const float header = 34.0f;
    m_R.Rect(0, 0, m_Width, m_Height, {0, 0, 0, 0.5f});
    m_R.Shadow(x + 3, y + 8, w, h, 10.0f, 22.0f, Style.ShadowColor);
    m_R.Rect(x, y, w, h, Style.Panel, 8.0f);
    m_R.Rect(x, y, w, header, Style.PanelHeader, 8.0f);
    m_R.Rect(x, y + header - 8, w, 8, Style.PanelHeader);
    m_R.Rect(x, y + header, w, 1, Style.Border);
    m_R.RectOutline(x, y, w, h, Style.Border, 1.0f, 8.0f);
    m_R.IconImage(icon, x + 10, y + 8, 18);
    m_R.Text(x + 36, y + (header - m_R.LineHeight(1.05f)) * 0.5f, title, Style.Text, 1.05f);
    AddHitRect({0, 0, m_Width, m_Height});
    m_Panel = {x, y + header, w, h - header};
    m_PanelTitle = title;
    m_CursorX = x + 16;
    m_CursorY = y + header + 12;
    m_LastRight = m_CursorX;
    m_LastY = m_CursorY;
    m_SameLineX = -1;
    m_R.PushClip(x, y + header, w, h - header);
    outX = x + 16;
    outY = y + header + 12;
    return true;
}

void UIContext::EndModal() {
    if (!m_InModal) return;
    m_R.PopClip();
    m_InModal = false;
}

// =============================================================================
// Docked panels
// =============================================================================
bool UIContext::BeginDock(const std::string& title, Icon icon, float x, float y, float w, float h, bool* open) {
    const float header = 26.0f;
    m_R.Rect(x, y, w, h, Style.Panel);
    m_R.Rect(x, y, w, header, Style.PanelHeader);
    m_R.Rect(x, y + header - 1, w, 1, Style.Border);
    m_R.Rect(x, y, w, 2, Style.Accent * Vec4(1, 1, 1, 0.0f));
    m_R.IconImage(icon, x + 7, y + 5, 16);
    m_R.Text(x + 29, y + (header - m_R.LineHeight()) * 0.5f, title, Style.Text);
    AddHitRect({x, y, w, h});
    if (open) {
        const float s = 18.0f;
        if (IconButton(Icon::Close, x + w - s - 5, y + (header - s) * 0.5f, s, false, "Close panel")) *open = false;
    }
    m_Panel = {x, y + header, w, h - header};
    m_PanelTitle = title;
    m_CursorX = x + Style.Padding;
    m_CursorY = y + header + 6;
    m_LastRight = m_CursorX;
    m_LastY = m_CursorY;
    m_LineHeight = Style.ItemHeight;
    m_SameLineX = -1;
    m_R.PushClip(x, y + header, w, h - header);
    m_InDock = true;
    return !(open && !*open);
}

void UIContext::EndDock() {
    if (m_InDock) m_R.PopClip();
    m_InDock = false;
    m_SameLineX = -1;
}

} // namespace Lapis
