#pragma once
// Immediate-mode UI widgets on top of UIRenderer: menu bar with dropdowns and
// submenus, panels with labels/buttons/selectables, toolbar buttons, modal
// message boxes and a status bar.
//
//   ui.BeginFrame(w, h);
//   if (ui.BeginMenuBar()) {
//       if (ui.BeginMenu("File")) {
//           if (ui.MenuItem("Save", "Ctrl+S")) Save();
//           if (ui.BeginMenu("Templates")) { if (ui.MenuItem("First Person")) ...; ui.EndMenu(); }
//           ui.EndMenu();
//       }
//       ui.EndMenuBar();
//   }
//   ui.EndFrame(fbo);

#include <functional>
#include <string>
#include <vector>

#include "Lapis/Math/Math.h"
#include "Lapis/UI/UIRenderer.h"
#include "Lapis/UI/Icons.h"

namespace Lapis {

struct UIStyle {
    // Dark theme (Roblox Studio / Unreal inspired).
    Vec4 Text{0.87f, 0.88f, 0.90f, 1.0f};
    Vec4 TextDim{0.57f, 0.59f, 0.63f, 1.0f};
    Vec4 Background{0.145f, 0.148f, 0.16f, 1.0f};   // window / dock background
    Vec4 Bar{0.165f, 0.168f, 0.18f, 1.0f};          // menu bar, ribbon
    Vec4 Panel{0.18f, 0.183f, 0.196f, 1.0f};
    Vec4 PanelHeader{0.215f, 0.22f, 0.235f, 1.0f};
    Vec4 PanelAlt{0.195f, 0.198f, 0.212f, 1.0f};    // zebra rows / group backgrounds
    Vec4 Popup{0.2f, 0.205f, 0.22f, 0.99f};
    Vec4 Hover{0.2f, 0.45f, 0.85f, 1.0f};           // highlighted menu item
    Vec4 HoverFill{1.0f, 1.0f, 1.0f, 0.06f};        // subtle hover background
    Vec4 Active{0.17f, 0.37f, 0.7f, 1.0f};
    Vec4 Selection{0.16f, 0.4f, 0.78f, 1.0f};
    Vec4 Button{0.25f, 0.255f, 0.275f, 1.0f};
    Vec4 Field{0.125f, 0.128f, 0.14f, 1.0f};        // text / number fields
    Vec4 FieldBorder{0.3f, 0.31f, 0.33f, 1.0f};
    Vec4 Border{0.08f, 0.08f, 0.09f, 1.0f};
    Vec4 Separator{0.26f, 0.265f, 0.285f, 1.0f};
    Vec4 Accent{0.38f, 0.66f, 1.0f, 1.0f};
    Vec4 AxisX{0.86f, 0.3f, 0.3f, 1.0f};
    Vec4 AxisY{0.4f, 0.78f, 0.35f, 1.0f};
    Vec4 AxisZ{0.35f, 0.55f, 0.95f, 1.0f};
    Vec4 ShadowColor{0.0f, 0.0f, 0.0f, 0.45f};
    float BarHeight = 28.0f;
    float ItemHeight = 25.0f;
    float Padding = 8.0f;
    float Rounding = 4.0f;
    float PopupRounding = 6.0f;
    float LabelColumn = 0.46f;    // settings rows: fraction of the width used by the label
};

class UIContext : NonCopyable {
public:
    explicit UIContext(UIRenderer& renderer) : m_R(renderer) {}

    // Mouse state comes from Lapis::Input. width/height in pixels; scale =
    // UI scale (DPI scale x user preference). All widget coordinates are in
    // logical UI units (pixels / scale).
    void BeginFrame(u32 width, u32 height, float scale = 1.0f, float dt = 1.0f / 60.0f);
    float Width() const { return m_Width; }
    float Height() const { return m_Height; }
    void EndFrame(u32 targetFBO);

    // True when the mouse is over UI (or a menu/modal is open): the game or
    // editor camera should ignore mouse input this frame.
    bool WantsMouse() const { return m_WantsMouse; }
    bool AnyMenuOpen() const { return !m_OpenPath.empty(); }

    // --- menu bar -----------------------------------------------------------------
    bool BeginMenuBar();
    void EndMenuBar();
    bool BeginMenu(const std::string& label, bool enabled = true);
    void EndMenu();
    bool MenuItem(const std::string& label, const std::string& shortcut = "", bool checked = false, bool enabled = true);
    void MenuSeparator();
    void CloseMenus() { m_OpenPath.clear(); }

    // --- panels -------------------------------------------------------------------
    void BeginPanel(const std::string& title, float x, float y, float w, float h);
    void EndPanel();
    void Label(const std::string& text, const Vec4* color = nullptr);
    bool Button(const std::string& label, float width = 0.0f);
    bool Selectable(const std::string& label, bool selected);
    void SameLine(float spacing = 6.0f);
    void Spacing(float pixels = 6.0f);

    // Standalone button at an absolute position (toolbars).
    bool ButtonAt(const std::string& label, float x, float y, float w, float h, bool active = false);

    // ---- settings widgets (label column + control column, full panel width) ----
    bool Tabs(const std::vector<std::string>& tabs, int& current);
    bool Checkbox(const std::string& label, bool& value);
    bool SliderFloat(const std::string& label, float& value, float min, float max, float step, const std::string& display);
    // Cycles through options with < > buttons. reasons[i] non-empty = option is
    // unavailable here (still selectable, shown dimmed with the reason);
    // hidden[i] = never offered.
    bool Option(const std::string& label, int& value, const std::vector<std::string>& options,
                const std::vector<std::string>& reasons = {}, const std::vector<bool>& hidden = {});
    void Heading(const std::string& text);
    bool LastItemHovered() const { return m_LastHovered; }
    float CursorY() const { return m_CursorY; }

    // Vertical scroll region inside the current panel (rows outside are skipped).
    void BeginScroll(float height, float& scroll);
    void EndScroll();

    // --- modal message box ----------------------------------------------------------
    void OpenMessage(const std::string& title, const std::string& text);
    bool IsMessageOpen() const { return !m_MessageTitle.empty(); }
    // Centered progress window (call every frame while work is running).
    void ProgressDialog(const std::string& title, const std::string& step, float fraction);

    // --- generic interaction (custom widgets: trees, toolbars, grids) ------------
    bool IsHovered(float x, float y, float w, float h) const { return Hovered({x, y, w, h}); }
    bool IsClicked(float x, float y, float w, float h) const { return Clicked({x, y, w, h}); }
    bool IsRightClicked(float x, float y, float w, float h) const;
    bool IsDoubleClicked(float x, float y, float w, float h) const { return m_DoubleClick && Clicked({x, y, w, h}); }
    void BlockMouse(float x, float y, float w, float h) { AddHitRect({x, y, w, h}); }   // UI covers this area
    Vec2 MousePos() const { return m_Mouse; }
    bool MouseDown() const { return m_MouseDown; }
    bool MousePressed() const { return m_MousePressed; }
    bool MouseReleased() const { return m_MouseReleased; }

    // Icon button (toolbar / ribbon). label below the icon when big, tooltip on hover.
    bool IconButton(Icon icon, float x, float y, float size, bool active = false, const std::string& tooltip = "", bool enabled = true);
    bool RibbonButton(Icon icon, const std::string& label, float x, float y, float w, float h, bool active = false,
                      const std::string& tooltip = "", bool enabled = true);

    // ---- fields (absolute rectangles) -----------------------------------------
    enum InputFlags : u32 { InputLive = 1, InputSelectAll = 2, InputNumeric = 4 };
    // Text field. Returns true when the edit is committed (Enter / click away /
    // Tab), or on every change with InputLive. Esc cancels.
    bool InputText(const std::string& id, std::string& value, float x, float y, float w, float h,
                   const std::string& placeholder = "", u32 flags = 0);
    // Number field: drag horizontally to change, click to type. Returns true on change.
    // `accent` draws a colored axis tag (X/Y/Z) at the left.
    bool DragFloat(const std::string& id, float& value, float x, float y, float w, float h, float speed = 0.05f,
                   const char* format = "%.2f", const Vec4* accent = nullptr, float min = -1e9f, float max = 1e9f);
    // Drop-down list. Returns true when a different option was picked.
    bool Combo(const std::string& id, int& current, const std::vector<std::string>& options, float x, float y, float w, float h);
    bool CheckboxAt(const std::string& id, bool& value, float x, float y, float size);
    // True the frame a field / drag / combo interaction began (record undo here).
    bool ItemActivated() const { return m_ItemActivated; }
    bool ConsumeActivated() { const bool a = m_ItemActivated; m_ItemActivated = false; return a; }
    // Gives a text field keyboard focus (e.g. rename on F2), with all text selected.
    void SetFocus(const std::string& id, const std::string& text);
    bool WantsKeyboard() const { return m_FocusID != 0; }     // a text field is being edited
    void ClearFocus() { m_FocusID = 0; }

    // Drag handle that moves a panel border. Returns true while dragging.
    bool Splitter(const std::string& id, float& value, float x, float y, float w, float h, bool horizontalDrag, float min, float max);

    // ---- popups / modals ------------------------------------------------------
    // Context menu: OpenPopup(id) on right click, then each frame
    // if (BeginPopup(id)) { MenuItem(...); EndPopup(); }
    void OpenPopup(const std::string& id);
    void OpenPopup(const std::string& id, float x, float y);   // at a position (e.g. under a button)
    bool IsPopupOpen(const std::string& id) const { return !m_OpenPath.empty() && m_OpenPath[0] == "#popup:" + id; }
    // True while this field / drag widget is being edited.
    bool IsActive(const std::string& id) const { const u64 f = FieldID(id); return m_FocusID == f || m_DragID == f; }
    bool BeginPopup(const std::string& id, float width = 220.0f);
    void EndPopup() { EndMenu(); }
    // Modal dialog (dims everything else). Returns the content rect via x/y/w/h.
    bool BeginModal(const std::string& title, float w, float h, float& outX, float& outY, Icon icon = Icon::Logo);
    void EndModal();
    bool ModalActive() const { return m_InModal || m_ModalPrev; }

    // Docked panel with a title bar (icon + title + optional close button).
    // Content is clipped; returns false if *open was set to false by the close button.
    bool BeginDock(const std::string& title, Icon icon, float x, float y, float w, float h, bool* open = nullptr);
    void EndDock();

    void Tooltip(const std::string& text);

    // Free-form floating overlay (palettes, pickers) drawn after everything
    // else: blocks clicks to what's underneath like a popup.
    void BeginOverlay(float x, float y, float w, float h);
    void EndOverlay();    // for the last hovered item (shows after a short delay)

    // --- clipboard (set by the application) ---
    std::function<std::string()> GetClipboard;
    std::function<void(const std::string&)> SetClipboard;

    // --- misc -------------------------------------------------------------------
    void StatusBar(const std::string& text);
    void TextOverlay(float x, float y, const std::string& text, const Vec4& color, float scale = 1.0f, bool shadow = true);

    UIStyle Style;
    UIRenderer& Renderer() { return m_R; }

private:
    struct Rect { float X, Y, W, H; bool Contains(const Vec2& p) const { return p.x >= X && p.x < X + W && p.y >= Y && p.y < Y + H; } };
    struct MenuLevel { float X, Y, W, CursorY; size_t Shadow, Background; std::string Label; };

    bool Hovered(const Rect& r) const;   // hover allowed for the current layer
    bool Clicked(const Rect& r) const;
    void AddHitRect(const Rect& r) { m_HitRects.push_back(r); }
    void DrawMessage();

    UIRenderer& m_R;
    Vec2 m_Mouse;
    bool m_MouseDown = false, m_MousePressed = false, m_MouseReleased = false;
    bool m_WantsMouse = false;
    float m_Width = 1, m_Height = 1;

    // Menus
    std::vector<std::string> m_OpenPath;        // labels of open menus, outermost first
    std::vector<MenuLevel>   m_MenuStack;
    std::vector<Rect>        m_PopupRects, m_PrevPopupRects;
    float m_BarCursorX = 0.0f;
    bool  m_InMenuBar = false;
    bool  m_MenuClickConsumed = false;
    bool  m_BuildingPopup = false;

    // Panels
    Rect  m_Panel{};
    float m_CursorX = 0, m_CursorY = 0, m_LineHeight = 0, m_SameLineX = -1;

    std::vector<Rect> m_HitRects, m_PrevHitRects;

    // Settings widgets
    bool RowBegin(float height, Rect& row);   // false = scrolled out of view
    u64  WidgetID(const std::string& label) const;
    std::string m_PanelTitle;
    float m_LastRight = 0, m_LastY = 0;       // last item, for SameLine
    u64   m_ActiveID = 0;                     // slider being dragged
    bool  m_LastHovered = false;
    bool  m_Scrolling = false;
    float m_ScrollTop = 0, m_ScrollBottom = 0, m_ScrollContentStart = 0;
    float* m_ScrollValue = nullptr;

    std::string m_MessageTitle, m_MessageText;

    // Fields / focus
    u64   m_FocusID = 0;
    bool  m_FocusSeen = false;           // focused field was drawn this frame
    std::string m_EditBuffer;
    int   m_Caret = 0, m_SelAnchor = 0;
    float m_EditScroll = 0.0f;
    bool  m_ItemActivated = false;
    bool  m_DoubleClick = false;
    double m_LastClickTime = -1.0, m_Clock = 0.0;
    Vec2  m_LastClickPos;
    // Drag numbers
    u64   m_DragID = 0;
    Vec2  m_DragStart;
    float m_DragStartValue = 0.0f;
    bool  m_DragMoved = false;
    // Combo popup (drawn on top in EndFrame; the choice is returned next frame)
    struct ComboState { u64 ID = 0; float X = 0, Y = 0, W = 0, H = 0, Scroll = 0; std::vector<std::string> Options; int Current = 0; };
    ComboState m_Combo;
    bool  m_ComboJustOpened = false;
    // Context popups
    Vec2  m_PopupAnchor;
    float m_LastPopupHeight = 120.0f;
    u64   m_ComboResultID = 0;
    int   m_ComboResult = -1;
    void  DrawComboPopup();
    // Modal
    bool  m_InModal = false, m_ModalThisFrame = false, m_ModalPrev = false;
    // Tooltip
    std::string m_TooltipText, m_TooltipKey, m_HoverKey;
    double m_HoverStart = 0.0;
    // Text field commit that happened when focus moved to another field
    u64   m_PendingCommitID = 0;
    std::string m_PendingCommit;
    // Docks
    bool  m_InDock = false;
    u64   FieldID(const std::string& id) const { return (u64)std::hash<std::string>{}(id) | 1ull; }
};

} // namespace Lapis
