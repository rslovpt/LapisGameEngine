// Lapis Editor - window layout in the style of Unreal Engine 5's level editor:
// menu bar, document tabs, main toolbar, the panels around the viewport, the
// viewport toolbar, the bottom bar and notification toasts.

#include "EditorApp.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "Lapis/Scripting/Python/PythonScripting.h"

namespace LapisEditor {

namespace {
    constexpr float Edge = 2.0f;            // window border around the panels
    constexpr float MoveSnaps[] = {0.05f, 0.1f, 0.25f, 0.5f, 1.0f, 2.0f, 5.0f, 10.0f};
    constexpr float RotateSnaps[] = {1.0f, 5.0f, 10.0f, 15.0f, 30.0f, 45.0f, 90.0f};
    constexpr float CameraSpeeds[] = {1.0f, 2.0f, 4.0f, 8.0f, 16.0f, 32.0f, 64.0f};

    std::string FormatSnap(float v) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), v < 1.0f ? "%.2g" : "%.0f", (double)v);
        return buf;
    }
}

// =============================================================================
// layout
// =============================================================================
void EditorApp::ComputeLayout(float w, float h) {
    const float top = MenuBarHeight + DocTabHeight + ToolbarHeight + PanelGap;
    const float bottom = h - StatusHeight - PanelGap;
    const bool right = m_Settings.ShowExplorer || m_Settings.ShowProperties;
    float leftW = m_Settings.ShowToolbox ? m_Settings.LeftWidth : 0.0f;
    float rightW = right ? m_Settings.RightWidth : 0.0f;
    // Keep at least 240 units of viewport.
    const float spare = w - 240.0f - 2 * Edge;
    if (leftW + rightW > spare) {
        const float k = std::max(0.0f, spare) / std::max(leftW + rightW, 1.0f);
        leftW *= k;
        rightW *= k;
    }
    const float cx0 = leftW > 0 ? Edge + leftW + PanelGap : Edge;
    const float cx1 = rightW > 0 ? w - Edge - rightW - PanelGap : w - Edge;
    const float maxBottom = std::max(80.0f, bottom - top - ViewportToolbarHeight - 120.0f);
    const float outH = m_Settings.ShowOutput ? std::min(m_Settings.BottomHeight, maxBottom) : 0.0f;
    m_LeftDock = {Edge, top, leftW, bottom - top};
    m_RightDock = {w - Edge - rightW, top, rightW, bottom - top};
    m_BottomDock = {cx0, bottom - outH, cx1 - cx0, outH};
    const float vy = top + ViewportToolbarHeight;
    const float vh = (outH > 0 ? bottom - outH - PanelGap : bottom) - vy;
    m_Viewport = {cx0, vy, std::max(1.0f, cx1 - cx0), std::max(1.0f, vh)};
}

// =============================================================================
// frame
// =============================================================================
void EditorApp::OnUI(UIContext& ui) {
    const float w = ui.Width(), h = ui.Height();
    ComputeLayout(w, h);
    UIRenderer& r = ui.Renderer();
    const float top = MenuBarHeight + DocTabHeight + ToolbarHeight + PanelGap, bottom = h - StatusHeight - PanelGap;

    // Window background everywhere except the viewport (the 3D view is drawn
    // before the UI, so the viewport rectangle must stay uncovered).
    {
        const Vec4& v = m_Viewport;
        const Vec4& bg = ui.Style.Background;
        r.Rect(0, 0, w, v.y, bg);
        r.Rect(0, v.y + v.w, w, h - v.y - v.w, bg);
        r.Rect(0, v.y, v.x, v.w, bg);
        r.Rect(v.x + v.z, v.y, w - v.x - v.z, v.w, bg);
    }

    // ---- docks + splitters ----
    if (m_LeftDock.z > 0) {
        DrawToolbox(ui, m_LeftDock.x, m_LeftDock.y, m_LeftDock.z, m_LeftDock.w);
        float edge = m_Settings.LeftWidth;
        if (ui.Splitter("split_left", edge, m_LeftDock.x + m_LeftDock.z, top, PanelGap, bottom - top, true, 180.0f, std::min(600.0f, w * 0.4f)))
            m_Settings.LeftWidth = edge;
    }
    if (m_RightDock.z > 0) {
        const float x = m_RightDock.x, y = m_RightDock.y, rw = m_RightDock.z, rh = m_RightDock.w;
        float pos = x - PanelGap;
        if (ui.Splitter("split_right", pos, x - PanelGap, top, PanelGap, rh, true, w * 0.45f, w - 220.0f))
            m_Settings.RightWidth = Clamp(w - Edge - pos - PanelGap, 220.0f, 700.0f);
        const bool both = m_Settings.ShowExplorer && m_Settings.ShowProperties;
        const float splitY = both ? std::floor(y + rh * m_Settings.RightSplit) : (m_Settings.ShowExplorer ? y + rh : y);
        if (m_Settings.ShowExplorer) DrawExplorer(ui, x, y, rw, splitY - y - (both ? PanelGap * 0.5f : 0.0f));
        if (m_Settings.ShowProperties) DrawProperties(ui, x, splitY + (both ? PanelGap * 0.5f : 0.0f), rw, y + rh - splitY - (both ? PanelGap * 0.5f : 0.0f));
        if (both) {
            float sp = splitY - PanelGap * 0.5f;
            if (ui.Splitter("split_rightv", sp, x, splitY - PanelGap * 0.5f, rw, PanelGap, false, y + 80.0f, y + rh - 80.0f))
                m_Settings.RightSplit = Clamp((sp + PanelGap * 0.5f - y) / rh, 0.15f, 0.85f);
        }
    }
    if (m_BottomDock.w > 0) {
        const float bx = m_BottomDock.x, by = m_BottomDock.y, bw = m_BottomDock.z, bh = m_BottomDock.w;
        DrawBottomPanel(ui, bx, by, bw, bh);
        float pos = by - PanelGap;
        if (ui.Splitter("split_bottom", pos, bx, by - PanelGap, bw, PanelGap, false, top + ViewportToolbarHeight + 120.0f, bottom - 80.0f))
            m_Settings.BottomHeight = Clamp(bottom - pos - PanelGap, 80.0f, 600.0f);
    }

    DrawViewportToolbar(ui);
    DrawViewportChrome(ui);
    DrawStatusBar(ui);
    DrawMainToolbar(ui);
    DrawDocumentTabs(ui);
    DrawNotification(ui);
    DrawMenuBar(ui);              // last of the bars: its menus open on top

    // ---- popups and dialogs (on top) ----
    DrawToolbarPopups(ui);
    DrawPanelPopups(ui);
    DrawEntityContextMenu(ui);
    DrawAddComponentMenu(ui);
    DrawColorPalette(ui);
    if (m_ShowSettings) DrawSettingsDialog(ui);
    if (m_ShowViewportQuality) DrawViewportQualityDialog(ui);
    if (m_ShowGraphics) DrawGameGraphicsDialog(ui);
    if (m_ShowNewProject) DrawNewProjectDialog(ui);
    if (m_ShowExport) DrawExportDialog(ui);
    UpdateExport(ui);
}

// =============================================================================
// menu bar
// =============================================================================
void EditorApp::DrawFileMenuItems(UIContext& ui) {
    const bool hasProject = !m_Project.Directory.empty();
    ui.MenuHeading("PROJECT");
    if (ui.MenuItem("New Project...", "", false, !m_Playing)) { m_ShowNewProject = true; m_NewProjectName = "MyGame"; }
    if (ui.BeginMenu("Open Project")) {
        bool any = false;
        for (const std::string& recent : m_Settings.RecentProjects) {
            if (!LapisApp::HasProject(recent)) continue;
            any = true;
            if (ui.MenuItem(fs::path(recent).filename().string(), "", fs::path(recent) == fs::path(m_Project.Directory))) OpenProject(recent);
        }
        std::error_code ec;
        bool header = false;
        for (auto& entry : fs::directory_iterator(m_ProjectsRoot, ec)) {
            if (!LapisApp::HasProject(entry.path())) continue;
            const std::string abs = fs::absolute(entry.path()).lexically_normal().string();
            if (std::find(m_Settings.RecentProjects.begin(), m_Settings.RecentProjects.end(), abs) != m_Settings.RecentProjects.end()) continue;
            if (!header && any) ui.MenuSeparator();
            header = true;
            any = true;
            if (ui.MenuItem(entry.path().filename().string())) OpenProject(entry.path().string());
        }
        if (any) ui.MenuSeparator();
        if (ui.MenuItem("Browse...")) {
            const std::string dir = LapisApp::BrowseForFolder("Open a Lapis project folder (contains project.lapis)", m_ProjectsRoot.string());
            if (!dir.empty()) {
                if (LapisApp::HasProject(dir)) OpenProject(dir);
                else ui.OpenMessage("Open Project", "That folder has no project.lapis:\n" + dir);
            }
        }
        ui.EndMenu();
    }
    if (ui.MenuItem("Open Project Folder", "", false, hasProject)) LapisApp::OpenInShell(m_Project.Directory);
    if (ui.MenuItem("Open in VS Code", "", false, hasProject)) {
        LapisApp::OpenInVSCode(m_Project.Directory);
        m_Status = "Opened in VS Code - saved scripts hot-reload while playing";
    }
    ui.MenuHeading("LEVEL");
    if (ui.MenuItem("New Level", "", false, !m_Playing)) { RecordUndo(); NewDefaultScene(); }
    if (ui.MenuItem("Save Current Level", "Ctrl+S", false, !m_Playing && hasProject)) SaveScene();
    ui.MenuHeading("CREATE");
    if (ui.MenuItem("New Luau Script", "", false, hasProject)) NewScript(false);
    if (ui.MenuItem("New Python Script", "", false, hasProject)) NewScript(true);
    if (ui.MenuItem("Import 3D Model...", "", false, hasProject && !m_Playing)) ImportModel();
    ui.MenuHeading("PACKAGE");
    if (ui.MenuItem("Export Game...", "", false, hasProject && !m_Playing && !m_Export.Running)) OpenExportDialog();
    ui.MenuSeparator();
    if (ui.MenuItem("Exit", "Alt+F4")) Quit();
}

void EditorApp::DrawMenuBar(UIContext& ui) {
    UIRenderer& r = ui.Renderer();
    const float w = ui.Width();
    // The logo spans the menu bar and the document tab row, like Unreal's.
    const float logoArea = MenuBarHeight + DocTabHeight;
    r.Rect(0, MenuBarHeight, 46, DocTabHeight, ui.Style.Title);
    r.Rect(0, 0, 46, MenuBarHeight, ui.Style.Title);
    if (!ui.BeginMenuBar(46.0f)) return;
    r.Circle(23, logoArea * 0.5f, 17, ColorHex(0x2A2A2A));
    r.IconImage(Icon::Logo, 23 - 13, logoArea * 0.5f - 13, 26);

    const bool hasProject = !m_Project.Directory.empty();
    const bool edit = !m_Playing;
    const bool sel = (bool)GetScene()->GetEntity(m_Selected);
    if (ui.BeginMenu("File")) { DrawFileMenuItems(ui); ui.EndMenu(); }
    if (ui.BeginMenu("Edit")) {
        ui.MenuHeading("HISTORY");
        if (ui.MenuItem("Undo", "Ctrl+Z", false, edit && m_History.CanUndo())) Undo();
        if (ui.MenuItem("Redo", "Ctrl+Y", false, edit && m_History.CanRedo())) Redo();
        ui.MenuHeading("EDIT");
        if (ui.MenuItem("Duplicate", "Ctrl+D", false, edit && sel)) DuplicateSelected();
        if (ui.MenuItem("Delete", "Delete", false, edit && sel)) DeleteSelected();
        if (ui.MenuItem("Group", "Ctrl+G", false, edit && sel)) GroupSelected();
        if (ui.MenuItem("Rename", "F2", false, edit && sel)) { m_RenameEntity = m_Selected; m_RenameText = GetScene()->GetEntity(m_Selected).GetName(); }
        ui.MenuHeading("CONFIGURATION");
        if (ui.MenuItem("Editor Preferences...")) m_ShowSettings = true;
        if (ui.MenuItem("Project Settings (Game Graphics)...", "", false, hasProject)) m_ShowGraphics = true;
        ui.EndMenu();
    }
    if (ui.BeginMenu("Window")) {
        auto toggle = [&](const char* name, bool& flag) {
            if (ui.MenuItem(name, "", flag)) { flag = !flag; m_Settings.Save(); }
        };
        ui.MenuHeading("LEVEL EDITOR");
        toggle("Place Actors", m_Settings.ShowToolbox);
        toggle("Outliner", m_Settings.ShowExplorer);
        toggle("Details", m_Settings.ShowProperties);
        if (ui.MenuItem("Content Browser", "", m_Settings.ShowOutput && m_Settings.BottomTab == 0)) {
            const bool on = !(m_Settings.ShowOutput && m_Settings.BottomTab == 0);
            m_Settings.ShowOutput = on;
            m_Settings.BottomTab = 0;
            m_Settings.Save();
        }
        if (ui.MenuItem("Output Log", "", m_Settings.ShowOutput && m_Settings.BottomTab == 1)) {
            const bool on = !(m_Settings.ShowOutput && m_Settings.BottomTab == 1);
            m_Settings.ShowOutput = on;
            m_Settings.BottomTab = 1;
            m_Settings.Save();
        }
        if (ui.MenuItem("Script Editor", "Ctrl+E", m_ShowCode)) { m_ShowCode = !m_ShowCode; m_Code.SetFocus(m_ShowCode); }
        ui.MenuHeading("LAYOUT");
        if (ui.MenuItem("Larger UI")) { m_Settings.UIScale = std::min(3.0f, m_Settings.UIScale + 0.1f); m_Settings.Save(); }
        if (ui.MenuItem("Smaller UI")) { m_Settings.UIScale = std::max(0.5f, m_Settings.UIScale - 0.1f); m_Settings.Save(); }
        if (ui.MenuItem("Reset Layout")) {
            const EditorSettings defaults;
            m_Settings.LeftWidth = defaults.LeftWidth; m_Settings.RightWidth = defaults.RightWidth;
            m_Settings.BottomHeight = defaults.BottomHeight; m_Settings.RightSplit = defaults.RightSplit;
            m_Settings.UIScale = 1.0f;
            m_Settings.ShowExplorer = m_Settings.ShowProperties = m_Settings.ShowToolbox = m_Settings.ShowOutput = true;
            m_Settings.Save();
        }
        ui.EndMenu();
    }
    if (ui.BeginMenu("Tools")) {
        ui.MenuHeading("DEBUG");
        if (ui.MenuItem("Show Collision", "F1", GetScene()->DebugDrawColliders)) GetScene()->DebugDrawColliders = !GetScene()->DebugDrawColliders;
        if (ui.MenuItem("Stats Overlay", "", m_Settings.ShowStats)) { m_Settings.ShowStats = !m_Settings.ShowStats; m_Settings.Save(); }
        if (ui.MenuItem("Run Diagnostics")) {
            const std::string exe = (fs::path(LapisApp::ExeDir()) / ("LapisDiagnostics" + fs::path(Packager::DefaultRuntimePath()).extension().string())).string();
            if (!LapisApp::LaunchProcess(exe)) ui.OpenMessage("Diagnostics", "Could not start " + exe);
        }
        ui.MenuHeading("VIEWPORT");
        if (ui.MenuItem("Viewport Quality...")) m_ShowViewportQuality = true;
        if (ui.MenuItem("Focus Selection", "F", false, sel)) FocusSelected();
        ui.EndMenu();
    }
    if (ui.BeginMenu("Help")) {
        if (ui.MenuItem("Controls")) ShowControls();
        if (ui.MenuItem("Scripting Documentation")) LapisApp::OpenInShell((FindRepoFolder("Docs") / "Scripting.md").string());
        ui.MenuSeparator();
        if (ui.MenuItem("About Lapis")) {
            ui.OpenMessage("About Lapis Engine", std::string("Lapis Engine ") + EngineVersion +
                "\nC++17 game engine: DirectX 12 / OpenGL rendering,\nLuau + Python scripting, rigid body physics.");
        }
        ui.EndMenu();
    }
    ui.EndMenuBar();

    // Right: project name (and a PLAYING badge), like Unreal's title.
    const std::string title = m_Project.Directory.empty() ? std::string("No project") : m_Project.Name;
    float tx = w - r.TextWidth(title) - 16;
    r.Text(tx, (MenuBarHeight - r.LineHeight()) * 0.5f, title, ui.Style.Text);
    if (m_Playing) {
        const char* playing = "PLAYING";
        const float pw = r.TextWidth(playing, 0.8f, Font::Bold) + 16;
        tx -= pw + 12;
        r.Rect(tx, 7, pw, MenuBarHeight - 14, ui.Style.Green * Vec4(0.55f, 0.55f, 0.55f, 1.0f), 3);
        r.Text(tx + 8, (MenuBarHeight - r.LineHeight(0.8f)) * 0.5f, playing, ui.Style.TextBright, 0.8f, Font::Bold);
    }
}

// =============================================================================
// document tabs (level / scripts)
// =============================================================================
void EditorApp::DrawDocumentTabs(UIContext& ui) {
    UIRenderer& r = ui.Renderer();
    const float y = MenuBarHeight, h = DocTabHeight;
    r.Rect(0, y, ui.Width(), h, ui.Style.Title);
    ui.BlockMouse(0, y, ui.Width(), h);
    auto tab = [&](float& tx, Icon icon, const Vec4& iconTint, const std::string& label, bool active) {
        const float tw = r.TextWidth(label) + 46;
        const bool hov = ui.IsHovered(tx, y + 2, tw, h - 2);
        if (active) r.Rect(tx, y + 3, tw, h, ui.Style.Panel, 4.0f);
        else if (hov) r.Rect(tx, y + 3, tw, h - 6, ui.Style.PanelHeader, 4.0f);
        r.IconImage(icon, tx + 9, y + 3 + (h - 3 - 15) * 0.5f, 15, iconTint);
        r.Text(tx + 30, y + 3 + (h - 3 - r.LineHeight()) * 0.5f, label, active ? ui.Style.TextBright : hov ? ui.Style.Text : ui.Style.TextDim);
        const bool clicked = hov && ui.MousePressed();
        tx += tw + 2;
        return clicked;
    };
    float tx = 50;
    const std::string level = GetScene()->GetName() + (m_Dirty ? "*" : "");
    if (tab(tx, Icon::Level, Vec4(1.0f), level, !m_ShowCode)) { m_ShowCode = false; m_Code.SetFocus(false); }
    if (m_Code.HasDocuments() || m_ShowCode) {
        std::string label = "Scripts";
        if (m_Code.AnyDirty()) label += "*";
        if (tab(tx, Icon::ScriptMono, ui.Style.Text, label, m_ShowCode)) { m_ShowCode = true; m_Code.SetFocus(true); }
    }
}

// =============================================================================
// main toolbar
// =============================================================================
bool EditorApp::ToolbarButton(UIContext& ui, float& x, float y, float h, Icon icon, const char* label, bool dropdown,
                              const std::string& tooltip, bool enabled, bool active, bool darkBackground) {
    UIRenderer& r = ui.Renderer();
    const UIStyle& st = ui.Style;
    const float iconSize = 18.0f;
    const float textW = label ? r.TextWidth(label) : 0.0f;
    const float w = 8 + iconSize + (label ? 7 + textW : 0.0f) + (dropdown ? 15.0f : 0.0f) + 8;
    const bool hov = enabled && ui.IsHovered(x, y, w, h);
    if (darkBackground) r.Rect(x, y, w, h, hov ? ColorHex(0x262626) : st.Field, st.Rounding);
    else if (active) r.Rect(x, y, w, h, st.Field, st.Rounding);
    else if (hov) r.Rect(x, y, w, h, ui.MouseDown() ? st.Field : st.Button, st.Rounding);
    const Vec4 tint = !enabled ? st.TextDisabled : active ? st.Accent : hov ? st.TextBright : st.Text;
    r.IconImage(icon, x + 8, y + (h - iconSize) * 0.5f, iconSize, tint);
    float cx = x + 8 + iconSize;
    if (label) {
        r.Text(cx + 7, y + (h - r.LineHeight()) * 0.5f, label, !enabled ? st.TextDisabled : hov ? st.TextBright : st.Text);
        cx += 7 + textW;
    }
    if (dropdown) r.IconImage(Icon::CaretDown, cx + 5, y + (h - 9) * 0.5f, 9, enabled ? (hov ? st.TextBright : st.Text) : st.TextDisabled);
    if (hov) ui.ShowTooltip(tooltip);
    const bool clicked = hov && ui.MousePressed();
    x += w + 2;
    return clicked;
}

void EditorApp::DrawMainToolbar(UIContext& ui) {
    UIRenderer& r = ui.Renderer();
    const UIStyle& st = ui.Style;
    const float w = ui.Width(), y0 = MenuBarHeight + DocTabHeight;
    r.Rect(0, y0, w, ToolbarHeight, st.Panel);
    ui.BlockMouse(0, y0, w, ToolbarHeight);
    const float by = y0 + 5, bh = ToolbarHeight - 10;
    const bool edit = !m_Playing;
    const bool hasProject = !m_Project.Directory.empty();
    auto separator = [&](float& x) { r.Rect(x + 4, y0 + 10, 1, ToolbarHeight - 20, st.Separator); x += 10; };

    float x = 8;
    if (ToolbarButton(ui, x, by, bh, Icon::Floppy, nullptr, false, "Save the current level (Ctrl+S)", edit && hasProject)) SaveScene();
    if (ToolbarButton(ui, x, by, bh, Icon::BrowseFolder, nullptr, false, "Open the Content Browser")) {
        m_Settings.ShowOutput = true;
        m_Settings.BottomTab = 0;
    }
    separator(x);
    {
        const float bx = x;
        if (ToolbarButton(ui, x, by, bh, Icon::SelectMode, "Selection Mode", true, "Select the editor tool", true, false, true))
            ui.OpenPopup("tb_mode", bx, by + bh + 2);
    }
    separator(x);
    {
        const float bx = x;
        if (ToolbarButton(ui, x, by, bh, Icon::QuickAdd, nullptr, true, "Quickly add actors to the level", edit))
            ui.OpenPopup("tb_add", bx, by + bh + 2);
    }
    {
        const float bx = x;
        if (ToolbarButton(ui, x, by, bh, Icon::ScriptMono, nullptr, true, "Scripts", hasProject)) ui.OpenPopup("tb_scripts", bx, by + bh + 2);
    }
    separator(x);

    // Play controls in a rounded group, like Unreal's.
    {
        const float gx = x, gw = 2 + 3 * (bh - 2) + 2;
        r.Rect(gx, by, gw, bh, st.Button, st.Rounding);
        float px = gx + 2;
        auto playButton = [&](Icon icon, const char* tip, bool enabled, const Vec4& tint) {
            const float s = bh - 4;
            const bool hov = enabled && ui.IsHovered(px, by + 2, s, s);
            if (hov) r.Rect(px, by + 2, s, s, ui.MouseDown() ? st.Field : st.Hover, 3);
            r.IconImage(icon, px + (s - 18) * 0.5f, by + 2 + (s - 18) * 0.5f, 18, enabled ? tint : st.TextDisabled);
            if (hov) ui.ShowTooltip(tip);
            const bool clicked = hov && ui.MousePressed();
            px += s + 2;
            return clicked;
        };
        if (playButton(Icon::PlayGreen, "Play in the level viewport (F5)", !m_Playing, Vec4(1.0f))) StartPlay();
        if (playButton(Icon::StopSquare, "Stop and restore the level (F5 / Esc)", m_Playing, ColorHex(0xEF5050))) StopPlay();
        const float kx = px;
        if (playButton(Icon::Kebab, "Play options", true, st.Text)) ui.OpenPopup("tb_play", kx, by + bh + 2);
        x = gx + gw + 2;
    }

    // Right side: Platforms and Settings.
    float rx = w - 8;
    const float settingsW = 8 + 18 + 7 + r.TextWidth("Settings") + 15 + 8;
    const float platformsW = 8 + 18 + 7 + r.TextWidth("Platforms") + 15 + 8;
    rx -= settingsW;
    {
        float bx = rx;
        if (ToolbarButton(ui, bx, by, bh, Icon::Gear, "Settings", true, "Editor and project settings")) ui.OpenPopup("tb_settings", rx, by + bh + 2);
    }
    rx -= platformsW + 4;
    {
        float bx = rx;
        if (ToolbarButton(ui, bx, by, bh, Icon::Platforms, "Platforms", true, "Package (export) the game", hasProject))
            ui.OpenPopup("tb_platforms", rx, by + bh + 2);
    }
}

void EditorApp::DrawQuickAddItems(UIContext& ui) {
    const bool edit = !m_Playing;
    ui.MenuHeading("BASIC");
    if (ui.MenuItem("Empty Actor", "", false, edit)) RunToolAction(ToolAction::Empty);
    if (ui.MenuItem("Cube", "", false, edit)) RunToolAction(ToolAction::Part);
    if (ui.MenuItem("Sphere", "", false, edit)) RunToolAction(ToolAction::Sphere);
    if (ui.MenuItem("Plane", "", false, edit)) RunToolAction(ToolAction::Plane);
    ui.MenuHeading("PHYSICS");
    if (ui.MenuItem("Physics Crate", "", false, edit)) RunToolAction(ToolAction::Crate);
    if (ui.MenuItem("Physics Ball", "", false, edit)) RunToolAction(ToolAction::Ball);
    ui.MenuHeading("LIGHTS & CAMERA");
    if (ui.MenuItem("Point Light", "", false, edit)) RunToolAction(ToolAction::PointLight);
    if (ui.MenuItem("Directional Light", "", false, edit)) RunToolAction(ToolAction::Sun);
    if (ui.MenuItem("Camera", "", false, edit)) RunToolAction(ToolAction::Camera);
    ui.MenuHeading("GAMEPLAY");
    if (ui.MenuItem("Spawn Point", "", false, edit)) RunToolAction(ToolAction::SpawnPoint);
    if (ui.MenuItem("Trigger Volume", "", false, edit)) RunToolAction(ToolAction::Trigger);
    if (ui.MenuItem("Script Actor", "", false, edit && !m_Project.Directory.empty())) RunToolAction(ToolAction::Script);
    RefreshProjectFiles();
    if (!m_ModelFiles.empty()) {
        ui.MenuHeading("PROJECT MODELS");
        for (size_t i = 0; i < m_ModelFiles.size() && i < 24; ++i) {
            if (ui.MenuItem(m_ModelNames[i], "", false, edit)) {
                if (Entity e = SpawnPrimitive(m_ModelFiles[i], false, m_ModelNames[i])) {
                    e.Get<MeshRendererComponent>().Tint = Vec4(1.0f);
                    e.Transform().Scale = Vec3(1.0f);
                }
            }
        }
    }
    ui.MenuSeparator();
    if (ui.MenuItem("Import 3D Model...", "", false, edit && !m_Project.Directory.empty())) ImportModel();
}

void EditorApp::DrawToolbarPopups(UIContext& ui) {
    const bool edit = !m_Playing;
    const bool hasProject = !m_Project.Directory.empty();
    if (ui.BeginPopup("tb_mode", 250.0f)) {
        ui.MenuHeading("TOOLS");
        if (ui.MenuItem("Select", "Q", m_GizmoMode == GizmoMode::Select)) m_GizmoMode = GizmoMode::Select;
        if (ui.MenuItem("Move", "W", m_GizmoMode == GizmoMode::Move)) m_GizmoMode = GizmoMode::Move;
        if (ui.MenuItem("Rotate", "E", m_GizmoMode == GizmoMode::Rotate)) m_GizmoMode = GizmoMode::Rotate;
        if (ui.MenuItem("Scale", "R", m_GizmoMode == GizmoMode::Scale)) m_GizmoMode = GizmoMode::Scale;
        ui.MenuHeading("SNAPPING");
        if (ui.MenuItem("Snap Moves and Rotations", "", m_Settings.Snap)) { m_Settings.Snap = !m_Settings.Snap; m_Settings.Save(); }
        ui.EndPopup();
    }
    if (ui.BeginPopup("tb_add", 250.0f)) { DrawQuickAddItems(ui); ui.EndPopup(); }
    if (ui.BeginPopup("tb_scripts", 260.0f)) {
        ui.MenuHeading("NEW");
        if (ui.MenuItem("New Luau Script", "", false, hasProject)) NewScript(false);
        if (ui.MenuItem("New Python Script", "", false, hasProject)) NewScript(true);
        RefreshProjectFiles();
        if (!m_ScriptFiles.empty()) {
            ui.MenuHeading("OPEN");
            for (size_t i = 0; i < m_ScriptFiles.size() && i < 20; ++i)
                if (ui.MenuItem(m_ScriptFiles[i])) OpenScript(m_ScriptFiles[i]);
        }
        ui.MenuSeparator();
        if (ui.MenuItem("Script Editor", "Ctrl+E", m_ShowCode)) { m_ShowCode = !m_ShowCode; m_Code.SetFocus(m_ShowCode); }
        if (ui.MenuItem("Open Project in VS Code", "", false, hasProject)) LapisApp::OpenInVSCode(m_Project.Directory);
        ui.EndPopup();
    }
    if (ui.BeginPopup("tb_play", 250.0f)) {
        ui.MenuHeading("PLAY");
        if (ui.MenuItem("Play in Viewport", "F5", false, !m_Playing)) StartPlay();
        if (ui.MenuItem("Stop", "Esc", false, m_Playing)) StopPlay();
        ui.MenuHeading("OPTIONS");
        if (ui.MenuItem("Show Collision", "F1", GetScene()->DebugDrawColliders)) GetScene()->DebugDrawColliders = !GetScene()->DebugDrawColliders;
        if (ui.MenuItem("Stats Overlay", "", m_Settings.ShowStats)) { m_Settings.ShowStats = !m_Settings.ShowStats; m_Settings.Save(); }
        if (ui.MenuItem("Game Graphics Settings...", "", false, hasProject)) m_ShowGraphics = true;
        ui.EndPopup();
    }
    if (ui.BeginPopup("tb_platforms", 260.0f)) {
        ui.MenuHeading("PACKAGING");
        if (ui.MenuItem("Package Project (Export Game)...", "", false, hasProject && edit && !m_Export.Running)) OpenExportDialog();
        if (ui.MenuItem("Open Export Folder")) {
            const std::string dir = m_Project.Export.OutputDir.empty() ? m_ExportRoot.string() : fs::path(m_Project.Export.OutputDir).string();
            std::error_code ec;
            fs::create_directories(dir, ec);
            LapisApp::OpenInShell(dir);
        }
        ui.MenuHeading("PLATFORMS");
        ui.MenuItem(std::string(Packager::HostPlatform()) + " (this computer)", "", true, false);
        ui.EndPopup();
    }
    if (ui.BeginPopup("tb_settings", 260.0f)) {
        ui.MenuHeading("EDITOR");
        if (ui.MenuItem("Editor Preferences...")) m_ShowSettings = true;
        if (ui.MenuItem("Viewport Quality...")) m_ShowViewportQuality = true;
        ui.MenuHeading("PROJECT");
        if (ui.MenuItem("Game Graphics Settings...", "", false, hasProject)) m_ShowGraphics = true;
        if (ui.MenuItem("Export Settings...", "", false, hasProject && edit && !m_Export.Running)) OpenExportDialog();
        ui.EndPopup();
    }
    // Viewport toolbar menus.
    if (ui.BeginPopup("vp_menu", 250.0f)) {
        ui.MenuHeading("VIEWPORT");
        if (ui.MenuItem("Stats Overlay", "", m_Settings.ShowStats)) { m_Settings.ShowStats = !m_Settings.ShowStats; m_Settings.Save(); }
        if (ui.MenuItem("Show Collision", "F1", GetScene()->DebugDrawColliders)) GetScene()->DebugDrawColliders = !GetScene()->DebugDrawColliders;
        if (ui.MenuItem("Reset Camera")) ResetEditorCamera();
        if (ui.MenuItem("Focus Selection", "F", false, (bool)GetScene()->GetEntity(m_Selected))) FocusSelected();
        ui.MenuSeparator();
        if (ui.MenuItem("Viewport Quality...")) m_ShowViewportQuality = true;
        ui.EndPopup();
    }
    if (ui.BeginPopup("vp_gridsnap", 160.0f)) {
        ui.MenuHeading("GRID SNAP");
        for (float v : MoveSnaps)
            if (ui.MenuItem(FormatSnap(v), "", std::fabs(m_Settings.MoveSnap - v) < 1e-4f)) { m_Settings.MoveSnap = v; m_Settings.Snap = true; m_Settings.Save(); }
        ui.EndPopup();
    }
    if (ui.BeginPopup("vp_rotsnap", 160.0f)) {
        ui.MenuHeading("ROTATION SNAP");
        for (float v : RotateSnaps)
            if (ui.MenuItem(FormatSnap(v) + " deg", "", std::fabs(m_Settings.RotateSnap - v) < 1e-4f)) { m_Settings.RotateSnap = v; m_Settings.Snap = true; m_Settings.Save(); }
        ui.EndPopup();
    }
    if (ui.BeginPopup("vp_camera", 230.0f)) {
        ui.MenuHeading("CAMERA");
        ui.MenuItem("Perspective", "", true, false);
        if (ui.MenuItem("Reset Camera")) ResetEditorCamera();
        if (ui.MenuItem("Focus Selection", "F", false, (bool)GetScene()->GetEntity(m_Selected))) FocusSelected();
        ui.EndPopup();
    }
    if (ui.BeginPopup("vp_speed", 170.0f)) {
        ui.MenuHeading("CAMERA SPEED");
        for (float v : CameraSpeeds)
            if (ui.MenuItem(FormatSnap(v), "", std::fabs(m_Settings.CameraSpeed - v) < 1e-3f)) { m_Settings.CameraSpeed = v; m_Settings.Save(); }
        ui.EndPopup();
    }
    if (ui.BeginPopup("vp_view", 230.0f)) {
        ui.MenuHeading("QUALITY");
        for (auto preset : {GraphicsSettings::Preset::Low, GraphicsSettings::Preset::Medium, GraphicsSettings::Preset::High, GraphicsSettings::Preset::Ultra}) {
            if (ui.MenuItem(GraphicsSettings::PresetName(preset))) {
                const bool vsync = m_Settings.Viewport.VSync;
                m_Settings.Viewport.ApplyPreset(preset);
                m_Settings.Viewport.VSync = vsync;
                m_Settings.Viewport.Fullscreen = false;
                m_Settings.Save();
                ApplyEditorGraphics();
            }
        }
        ui.MenuSeparator();
        if (ui.MenuItem("Viewport Quality...")) m_ShowViewportQuality = true;
        ui.EndPopup();
    }
    if (ui.BeginPopup("vp_show", 220.0f)) {
        ui.MenuHeading("SHOW");
        if (ui.MenuItem("Collision", "F1", GetScene()->DebugDrawColliders)) GetScene()->DebugDrawColliders = !GetScene()->DebugDrawColliders;
        if (ui.MenuItem("Stats", "", m_Settings.ShowStats)) { m_Settings.ShowStats = !m_Settings.ShowStats; m_Settings.Save(); }
        ui.EndPopup();
    }
}

// =============================================================================
// viewport toolbar + overlays
// =============================================================================
void EditorApp::DrawViewportToolbar(UIContext& ui) {
    UIRenderer& r = ui.Renderer();
    const UIStyle& st = ui.Style;
    const float x0 = m_Viewport.x, w = m_Viewport.z;
    const float y = m_Viewport.y - ViewportToolbarHeight;
    r.Rect(x0, y, w, ViewportToolbarHeight, st.Panel);
    ui.BlockMouse(x0, y, w, ViewportToolbarHeight);
    if (m_ShowCode) return;
    const float by = y + 4, bh = ViewportToolbarHeight - 8;

    float x = x0 + 6;
    {
        const float bx = x;
        if (ToolbarButton(ui, x, by, bh, Icon::Hamburger, nullptr, false, "Viewport options")) ui.OpenPopup("vp_menu", bx, by + bh + 2);
    }
    x += 4;
    // Transform tools in a recessed group.
    {
        const float s = bh, gx = x;
        r.Rect(gx, by, 4 * (s + 1) + 3, bh, st.PanelAlt, st.Rounding);
        float tx = gx + 2;
        auto tool = [&](Icon icon, GizmoMode mode, const char* tip) {
            const bool active = m_GizmoMode == mode;
            if (ui.IconButton(icon, tx, by + 1, s - 2, active, tip)) m_GizmoMode = mode;
            tx += s + 1;
        };
        tool(Icon::Cursor, GizmoMode::Select, "Select objects (Q)");
        tool(Icon::MoveArrows, GizmoMode::Move, "Move (W) - hold Ctrl to snap");
        tool(Icon::RotateArc, GizmoMode::Rotate, "Rotate (E)");
        tool(Icon::ScaleBox, GizmoMode::Scale, "Scale (R)");
        x = gx + 4 * (s + 1) + 3 + 6;
    }
    ui.IconButton(Icon::Globe, x, by + 1, bh - 2, false, "Transforms are in world space");
    x += bh + 6;
    r.Rect(x, by + 4, 1, bh - 8, st.Separator);
    x += 7;
    // Snapping: icon toggles snapping, the value opens a list.
    auto snapButton = [&](Icon icon, const std::string& value, bool degrees, const char* popup, const char* tip) {
        const float iconW = bh - 2;
        if (ui.IconButton(icon, x, by + 1, iconW, m_Settings.Snap, tip)) { m_Settings.Snap = !m_Settings.Snap; m_Settings.Save(); }
        x += iconW;
        const float vw = r.TextWidth(value) + (degrees ? 28.0f : 22.0f);
        const bool hov = ui.IsHovered(x, by + 1, vw, bh - 2);
        if (hov) r.Rect(x, by + 1, vw, bh - 2, st.Button, st.Rounding);
        const Vec4 color = m_Settings.Snap ? st.TextBright : st.Text;
        const float end = r.Text(x + 4, by + (bh - r.LineHeight()) * 0.5f, value, color);
        if (degrees) r.RectOutline(end + 1, by + (bh - r.LineHeight()) * 0.5f + 2, 4.5f, 4.5f, color, 1.0f, 2.25f);   // degree sign
        r.IconImage(Icon::CaretDown, x + vw - 13, by + (bh - 8) * 0.5f, 8, st.Text);
        if (hov && ui.MousePressed()) ui.OpenPopup(popup, x, by + bh + 2);
        x += vw + 4;
    };
    snapButton(Icon::GridSnap, FormatSnap(m_Settings.MoveSnap), false, "vp_gridsnap", "Snap moves to the grid");
    snapButton(Icon::AngleSnap, FormatSnap(m_Settings.RotateSnap), true, "vp_rotsnap", "Snap rotations (degrees)");

    // Right side: camera, speed, view mode, show flags.
    float rx = x0 + w - 6;
    auto rightButton = [&](Icon icon, const char* label, const char* popup, const char* tip) {
        const float bw = 8 + 18 + (label ? 7 + r.TextWidth(label) : 0.0f) + 15 + 8;
        rx -= bw + 2;
        float bx = rx;
        if (ToolbarButton(ui, bx, by, bh, icon, label, true, tip)) ui.OpenPopup(popup, rx, by + bh + 2);
    };
    rightButton(Icon::Visible, nullptr, "vp_show", "Show flags");
    rightButton(Icon::LitSphere, "Lit", "vp_view", "View mode and quality");
    const std::string speed = FormatSnap(m_Settings.CameraSpeed);
    rightButton(Icon::Speed, speed.c_str(), "vp_speed", "Camera speed (mouse wheel while flying)");
    rightButton(Icon::ViewCamera, "Perspective", "vp_camera", "Camera");
}

void EditorApp::DrawViewportChrome(UIContext& ui) {
    UIRenderer& r = ui.Renderer();
    if (m_ShowCode) {
        m_Code.Draw(ui, GetWindow(), m_Viewport.x, m_Viewport.y, m_Viewport.z, m_Viewport.w);
        return;
    }
    if (m_Playing) r.RectOutline(m_Viewport.x, m_Viewport.y, m_Viewport.z, m_Viewport.w, ui.Style.Green, 2.0f);
    if (m_Settings.ShowStats) {
        const RenderStats& s = GetRenderer().GetStats();
        const std::string text = Format("{} FPS   {} draws   {} tris   {} objects", std::lround(GetTime().FPS), s.DrawCalls,
                                        s.Triangles, GetScene()->EntityCount());
        const float tw = r.TextWidth(text, 0.92f);
        const float sx = m_Viewport.x + m_Viewport.z - tw - 14, sy = m_Viewport.y + 8;
        r.Rect(sx - 7, sy - 3, tw + 14, r.LineHeight(0.92f) + 6, {0.0f, 0.0f, 0.0f, 0.45f}, 3);
        r.Text(sx, sy, text, ui.Style.Green, 0.92f);
    }
    // Axis indicator (bottom-left), like Unreal's.
    {
        const float ax = m_Viewport.x + 26, ay = m_Viewport.y + m_Viewport.w - 26;
        const Quat rot = Quat::FromEuler({Radians(m_Pitch), Radians(m_Yaw), 0});
        const Quat inv = rot.Inverse();
        const Vec3 axes[3] = {Vec3(1, 0, 0), Vec3(0, 1, 0), Vec3(0, 0, 1)};
        const Vec4 colors[3] = {ui.Style.AxisX * Vec4(1.25f, 1.25f, 1.25f, 1), ui.Style.AxisY * Vec4(1.3f, 1.3f, 1.3f, 1), ui.Style.AxisZ * Vec4(1.3f, 1.3f, 1.3f, 1)};
        const char* names[3] = {"X", "Y", "Z"};
        for (int i = 0; i < 3; ++i) {
            const Vec3 v = inv * axes[i];
            const Vec2 end(ax + v.x * 16.0f, ay - v.y * 16.0f);
            r.Line(ax, ay, end.x, end.y, 1.5f, colors[i]);
            r.Text(end.x + (v.x >= 0 ? 2.0f : -9.0f), end.y - r.LineHeight(0.75f) * 0.5f, names[i], colors[i], 0.75f, Font::Bold);
        }
    }
}

// =============================================================================
// bottom bar
// =============================================================================
void EditorApp::DrawStatusBar(UIContext& ui) {
    UIRenderer& r = ui.Renderer();
    const UIStyle& st = ui.Style;
    const float w = ui.Width(), h = StatusHeight, y = ui.Height() - h;
    r.Rect(0, y, w, h, st.Panel);
    ui.BlockMouse(0, y, w, h);
    const float by = y + 3, bh = h - 6;
    float x = 4;
    const bool contentOn = m_Settings.ShowOutput && m_Settings.BottomTab == 0;
    const bool logOn = m_Settings.ShowOutput && m_Settings.BottomTab == 1;
    if (ToolbarButton(ui, x, by, bh, Icon::ContentDrawer, "Content Drawer", false, "Show / hide the Content Browser", true, contentOn)) {
        m_Settings.ShowOutput = !contentOn;
        m_Settings.BottomTab = 0;
        m_Settings.Save();
    }
    r.Rect(x + 2, by + 3, 1, bh - 6, st.Separator);
    x += 6;
    if (ToolbarButton(ui, x, by, bh, Icon::OutputLog, "Output Log", false, "Show / hide the Output Log", true, logOn)) {
        m_Settings.ShowOutput = !logOn;
        m_Settings.BottomTab = 1;
        m_Settings.Save();
    }
    // Console: runs Luau in the level.
    r.IconImage(Icon::Console, x + 6, by + (bh - 16) * 0.5f, 16, st.Text);
    r.Text(x + 27, by + (bh - r.LineHeight()) * 0.5f, "Cmd", st.Text);
    x += 27 + r.TextWidth("Cmd") + 8;
    const float cw = Clamp(w * 0.28f, 160.0f, 420.0f);
    std::string& cmd = m_Command;
    if (ui.InputText("command_bar", cmd, x, by, cw, bh, "Enter Console Command (Luau)")) {
        if (!cmd.empty()) {
            RunCommand(cmd);
            m_CommandHistory.push_back(cmd);
            cmd.clear();
            ui.SetFocus("command_bar", "");
        }
    }

    // Right side: save state, engine info, problems.
    float rx = w - 6;
    {
        const char* label = m_Dirty ? "Unsaved Changes" : "All Saved";
        const float bw = 8 + 18 + 7 + r.TextWidth(label) + 8;
        rx -= bw;
        float bx = rx;
        if (ToolbarButton(ui, bx, by, bh, m_Dirty ? Icon::Floppy : Icon::SaveAll, label, false,
                          m_Dirty ? "Save the level (Ctrl+S)" : "Everything is saved", m_Dirty && !m_Playing))
            SaveScene();
        if (m_Dirty) r.Circle(rx + 23, by + 6, 3, st.Warning);
    }
    r.Rect(rx - 6, by + 3, 1, bh - 6, st.Separator);
    const RHI::DeviceInfo& info = GetDevice().GetInfo();
    const std::string engine = Format("Lapis {}   {}   {} FPS", EngineVersion, RHI::APIName(info.Api), std::lround(GetTime().FPS));
    rx -= r.TextWidth(engine, 0.92f) + 16;
    r.Text(rx, y + (h - r.LineHeight(0.92f)) * 0.5f, engine, st.TextDim, 0.92f);
    size_t warns, errors;
    { std::lock_guard<std::mutex> lock(m_LogMutex); warns = m_LogWarnings; errors = m_LogErrors; }
    if (warns || errors) {
        const std::string e = std::to_string(errors), wn = std::to_string(warns);
        const float total = 20 + r.TextWidth(e, 0.92f) + 12 + 20 + r.TextWidth(wn, 0.92f) + 8;
        rx -= total + 10;
        const float ix = rx;
        r.IconImage(Icon::Error, ix, y + (h - 15) * 0.5f, 15);
        r.Text(ix + 19, y + (h - r.LineHeight(0.92f)) * 0.5f, e, st.Text, 0.92f);
        const float wx = ix + 31 + r.TextWidth(e, 0.92f);
        r.IconImage(Icon::Warning, wx, y + (h - 15) * 0.5f, 15);
        r.Text(wx + 19, y + (h - r.LineHeight(0.92f)) * 0.5f, wn, st.Text, 0.92f);
        if (ui.IsClicked(ix, y, total, h)) { m_Settings.ShowOutput = true; m_Settings.BottomTab = 1; m_OutputFollow = true; }
    }
}

// Unreal-style notification toast (bottom right of the viewport) for status messages.
void EditorApp::DrawNotification(UIContext& ui) {
    const double now = GetTime().TotalTime;
    if (m_Status != m_StatusShown) { m_StatusShown = m_Status; m_StatusTime = now; }
    if (m_StatusShown.empty()) return;
    const float age = (float)(now - m_StatusTime);
    const float life = 4.5f;
    if (age > life) return;
    const float alpha = age < 0.15f ? age / 0.15f : age > life - 0.6f ? (life - age) / 0.6f : 1.0f;
    UIRenderer& r = ui.Renderer();
    std::string text = m_StatusShown;
    const float maxW = std::max(200.0f, m_Viewport.z - 40.0f);
    while (text.size() > 8 && r.TextWidth(text) + 52 > maxW) text = text.substr(0, text.size() - 4) + "...";
    const float w = r.TextWidth(text) + 52, h = 38;
    const float x = m_Viewport.x + m_Viewport.z - w - 14, y = m_Viewport.y + m_Viewport.w - h - 14;
    const bool problem = m_StatusShown.find("FAIL") != std::string::npos || m_StatusShown.rfind("Could not", 0) == 0 ||
                         m_StatusShown.find("error") != std::string::npos;
    r.Shadow(x + 2, y + 4, w, h, 4, 12, {0, 0, 0, 0.5f * alpha});
    r.Rect(x, y, w, h, ui.Style.Panel * Vec4(1, 1, 1, alpha), 4);
    r.RectOutline(x, y, w, h, ui.Style.Separator * Vec4(1, 1, 1, alpha), 1, 4);
    r.IconImage(problem ? Icon::Warning : Icon::InfoMono, x + 12, y + (h - 18) * 0.5f, 18,
                (problem ? ui.Style.Warning : ui.Style.Accent) * Vec4(1, 1, 1, alpha));
    r.Text(x + 40, y + (h - r.LineHeight()) * 0.5f, text, ui.Style.TextBright * Vec4(1, 1, 1, alpha));
}

} // namespace LapisEditor
