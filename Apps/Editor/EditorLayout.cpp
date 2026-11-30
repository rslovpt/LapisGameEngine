// Lapis Editor - window layout: top bar (FILE + ribbon tabs), ribbon tools,
// docked panels with splitters, the viewport tab strip and the status bar.

#include "EditorApp.h"

#include <algorithm>
#include <cmath>

#include "Lapis/Scripting/Python/PythonScripting.h"

namespace LapisEditor {

namespace {
    const char* TabName(RibbonTab t) {
        switch (t) {
            case RibbonTab::Home: return "HOME";
            case RibbonTab::Model: return "MODEL";
            case RibbonTab::Test: return "TEST";
            case RibbonTab::View: return "VIEW";
        }
        return "";
    }
    constexpr float ButtonW = 56.0f;
}

// =============================================================================
// layout
// =============================================================================
void EditorApp::ComputeLayout(float w, float h) {
    const float top = TopBarHeight + RibbonHeight;
    const float bottom = h - StatusHeight;
    const bool right = m_Settings.ShowExplorer || m_Settings.ShowProperties;
    float leftW = m_Settings.ShowToolbox ? m_Settings.LeftWidth : 0.0f;
    float rightW = right ? m_Settings.RightWidth : 0.0f;
    // Keep at least 240 units of viewport.
    const float spare = w - 240.0f;
    if (leftW + rightW > spare) {
        const float k = std::max(0.0f, spare) / std::max(leftW + rightW, 1.0f);
        leftW *= k;
        rightW *= k;
    }
    const float cx0 = leftW > 0 ? leftW + SplitterSize : 0.0f;
    const float cx1 = rightW > 0 ? w - rightW - SplitterSize : w;
    float outH = m_Settings.ShowOutput ? std::min(m_Settings.BottomHeight, std::max(60.0f, bottom - top - TabStripHeight - 120.0f)) : 0.0f;
    const float outY = bottom - outH;
    m_LeftDock = {0, top, leftW, bottom - top};
    m_RightDock = {w - rightW, top, rightW, bottom - top};
    m_BottomDock = {cx0, outY, cx1 - cx0, outH};
    const float vy = top + TabStripHeight;
    const float vh = (outH > 0 ? outY - SplitterSize : bottom) - vy;
    m_Viewport = {cx0, vy, std::max(1.0f, cx1 - cx0), std::max(1.0f, vh)};
}

// =============================================================================
// frame
// =============================================================================
void EditorApp::OnUI(UIContext& ui) {
    const float w = ui.Width(), h = ui.Height();
    ComputeLayout(w, h);
    UIRenderer& r = ui.Renderer();
    const float top = TopBarHeight + RibbonHeight, bottom = h - StatusHeight;

    // ---- docks ----
    if (m_LeftDock.z > 0) {
        DrawToolbox(ui, m_LeftDock.x, m_LeftDock.y, m_LeftDock.z, m_LeftDock.w);
        float edge = m_Settings.LeftWidth;
        r.Rect(m_LeftDock.z, top, SplitterSize, bottom - top, ui.Style.Background);
        if (ui.Splitter("split_left", edge, m_LeftDock.z, top, SplitterSize, bottom - top, true, 150.0f, std::min(600.0f, w * 0.4f)))
            m_Settings.LeftWidth = edge;
    }
    if (m_RightDock.z > 0) {
        const float x = m_RightDock.x, y = m_RightDock.y, rw = m_RightDock.z, rh = m_RightDock.w;
        float pos = x - SplitterSize;
        r.Rect(x - SplitterSize, top, SplitterSize, rh, ui.Style.Background);
        if (ui.Splitter("split_right", pos, x - SplitterSize, top, SplitterSize, rh, true, w * 0.45f, w - 200.0f))
            m_Settings.RightWidth = Clamp(w - pos - SplitterSize, 200.0f, 700.0f);
        const bool both = m_Settings.ShowExplorer && m_Settings.ShowProperties;
        const float splitY = both ? std::floor(y + rh * m_Settings.RightSplit) : (m_Settings.ShowExplorer ? y + rh : y);
        if (m_Settings.ShowExplorer) DrawExplorer(ui, x, y, rw, splitY - y - (both ? SplitterSize * 0.5f : 0.0f));
        if (m_Settings.ShowProperties) DrawProperties(ui, x, splitY + (both ? SplitterSize * 0.5f : 0.0f), rw, y + rh - splitY - (both ? SplitterSize * 0.5f : 0.0f));
        if (both) {
            float sp = splitY - SplitterSize * 0.5f;
            if (ui.Splitter("split_rightv", sp, x, splitY - SplitterSize * 0.5f, rw, SplitterSize, false, y + 80.0f, y + rh - 80.0f))
                m_Settings.RightSplit = Clamp((sp + SplitterSize * 0.5f - y) / rh, 0.15f, 0.85f);
        }
    }
    if (m_BottomDock.w > 0) {
        const float bx = m_BottomDock.x, by = m_BottomDock.y, bw = m_BottomDock.z, bh = m_BottomDock.w;
        float pos = by - SplitterSize;
        r.Rect(bx, by - SplitterSize, bw, SplitterSize, ui.Style.Background);
        DrawOutput(ui, bx, by, bw, bh);
        if (ui.Splitter("split_bottom", pos, bx, by - SplitterSize, bw, SplitterSize, false, top + TabStripHeight + 120.0f, bottom - 60.0f))
            m_Settings.BottomHeight = Clamp(bottom - pos - SplitterSize, 60.0f, 600.0f);
    }

    DrawViewportChrome(ui);
    DrawRibbon(ui);
    DrawTopBar(ui);
    DrawStatusBar(ui);

    // ---- popups and dialogs (on top) ----
    DrawFileMenu(ui);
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
// top bar: logo, FILE, ribbon tabs, project name
// =============================================================================
void EditorApp::DrawTopBar(UIContext& ui) {
    UIRenderer& r = ui.Renderer();
    const float w = ui.Width(), h = TopBarHeight;
    r.Rect(0, 0, w, h, ui.Style.Background);
    ui.BlockMouse(0, 0, w, h);
    r.IconImage(Icon::Logo, 8, 5, 20);

    // FILE button (opens the file menu below it)
    const float fx = 34, fw = 54;
    const bool fileOpen = ui.IsPopupOpen("file");
    const bool fileHover = ui.IsHovered(fx, 4, fw, h - 8);
    r.Rect(fx, 4, fw, h - 8, fileOpen ? ui.Style.Active : fileHover ? ui.Style.Hover : ui.Style.Selection, ui.Style.Rounding);
    r.Text(fx + (fw - r.TextWidth("FILE")) * 0.5f, (h - r.LineHeight()) * 0.5f, "FILE", {1, 1, 1, 1});
    if (fileHover && ui.MousePressed()) {
        if (fileOpen) ui.CloseMenus(); else ui.OpenPopup("file", fx, h);
    }

    float x = fx + fw + 14;
    for (RibbonTab t : {RibbonTab::Home, RibbonTab::Model, RibbonTab::Test, RibbonTab::View}) {
        const char* name = TabName(t);
        const float tw = r.TextWidth(name) + 26;
        const bool active = m_Tab == t;
        const bool hov = ui.IsHovered(x, 0, tw, h);
        if (active) {
            r.Rect(x, 3, tw, h - 3, ui.Style.Bar, ui.Style.Rounding);
            r.Rect(x, h - 4, tw, 4, ui.Style.Bar);
            r.Rect(x + 6, h - 3, tw - 12, 2, ui.Style.Accent, 1);
        } else if (hov) {
            r.Rect(x, 3, tw, h - 6, ui.Style.HoverFill, ui.Style.Rounding);
        }
        r.Text(x + 13, (h - r.LineHeight()) * 0.5f, name, active ? ui.Style.Text : ui.Style.TextDim);
        if (hov && ui.MousePressed()) m_Tab = t;
        x += tw + 2;
    }

    // Right: project / scene name and play state.
    std::string title = m_Project.Directory.empty() ? "No project" : m_Project.Name + "  -  " + GetScene()->GetName();
    float tx = w - r.TextWidth(title) - 14;
    if (m_Playing) {
        const std::string playing = "PLAYING";
        const float pw = r.TextWidth(playing, 0.85f) + 14;
        tx -= pw + 10;
        r.Rect(tx + r.TextWidth(title) + 10, 7, pw, h - 14, {0.15f, 0.55f, 0.25f, 1}, 8);
        r.Text(tx + r.TextWidth(title) + 17, (h - r.LineHeight(0.85f)) * 0.5f, playing, {1, 1, 1, 1}, 0.85f);
    }
    r.Text(tx, (h - r.LineHeight()) * 0.5f, title, ui.Style.TextDim);
}

void EditorApp::DrawFileMenu(UIContext& ui) {
    if (!ui.BeginPopup("file", 270.0f)) return;
    const bool hasProject = !m_Project.Directory.empty();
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
    if (ui.MenuItem("Save", "Ctrl+S", false, !m_Playing && hasProject)) SaveScene();
    if (ui.MenuItem("New Scene", "", false, !m_Playing)) { RecordUndo(); NewDefaultScene(); }
    ui.MenuSeparator();
    if (ui.MenuItem("New Luau Script", "", false, hasProject)) NewScript(false);
    if (ui.MenuItem("New Python Script", "", false, hasProject)) NewScript(true);
    if (ui.MenuItem("Import 3D Model...", "", false, hasProject && !m_Playing)) ImportModel();
    ui.MenuSeparator();
    if (ui.MenuItem("Export Game...", "", false, hasProject && !m_Playing && !m_Export.Running)) OpenExportDialog();
    if (ui.MenuItem("Game Graphics Settings...", "", false, hasProject)) m_ShowGraphics = true;
    if (ui.MenuItem("Editor Settings...")) m_ShowSettings = true;
    ui.MenuSeparator();
    if (ui.MenuItem("Open Project Folder", "", false, hasProject)) LapisApp::OpenInShell(m_Project.Directory);
    if (ui.MenuItem("Open Project in VS Code", "", false, hasProject)) {
        LapisApp::OpenInVSCode(m_Project.Directory);
        m_Status = "Opened in VS Code - saved scripts hot-reload while playing";
    }
    ui.MenuSeparator();
    if (ui.MenuItem("Exit", "Alt+F4")) Quit();
    ui.EndPopup();
}

// =============================================================================
// ribbon
// =============================================================================
float EditorApp::RibbonGroup(UIContext& ui, float x, const std::string& name, float width) {
    UIRenderer& r = ui.Renderer();
    const float y = TopBarHeight;
    const float labelY = y + RibbonHeight - r.LineHeight(0.78f) - 4;
    r.Text(x + (width - r.TextWidth(name, 0.78f)) * 0.5f, labelY, name, ui.Style.TextDim, 0.78f);
    r.Rect(x + width + 6, y + 8, 1, RibbonHeight - 16, ui.Style.Separator);
    return x + width + 13;
}

void EditorApp::DrawRibbon(UIContext& ui) {
    UIRenderer& r = ui.Renderer();
    const float w = ui.Width(), y0 = TopBarHeight;
    r.Rect(0, y0, w, RibbonHeight, ui.Style.Bar);
    r.Rect(0, y0 + RibbonHeight - 1, w, 1, ui.Style.Border);
    ui.BlockMouse(0, y0, w, RibbonHeight);
    const float by = y0 + 4, bh = RibbonHeight - 24;
    const bool edit = !m_Playing;
    const bool sel = (bool)GetScene()->GetEntity(m_Selected);
    const bool hasProject = !m_Project.Directory.empty();
    float x = 10;
    auto btn = [&](Icon icon, const char* label, bool active, const char* tip, bool enabled = true) {
        const bool clicked = ui.RibbonButton(icon, label, x, by, ButtonW, bh, active, tip, enabled);
        x += ButtonW + 2;
        return clicked && enabled;
    };
    auto group = [&](float start, const char* name) { x = RibbonGroup(ui, start, name, x - start - 2); };

    auto tools = [&] {
        const float g = x;
        if (btn(Icon::Select, "Select", m_GizmoMode == GizmoMode::Select, "Select objects (Ctrl+1)")) m_GizmoMode = GizmoMode::Select;
        if (btn(Icon::Move, "Move", m_GizmoMode == GizmoMode::Move, "Move tool (Ctrl+2) - hold Ctrl to snap")) m_GizmoMode = GizmoMode::Move;
        if (btn(Icon::Scale, "Scale", m_GizmoMode == GizmoMode::Scale, "Scale tool (Ctrl+3)")) m_GizmoMode = GizmoMode::Scale;
        if (btn(Icon::Rotate, "Rotate", m_GizmoMode == GizmoMode::Rotate, "Rotate tool (Ctrl+4)")) m_GizmoMode = GizmoMode::Rotate;
        group(g, "Tools");
    };
    auto test = [&] {
        const float g = x;
        if (btn(Icon::Play, "Play", m_Playing, "Play the game in the editor (F5)", !m_Playing)) StartPlay();
        if (btn(Icon::Stop, "Stop", false, "Stop and restore the scene (F5)", m_Playing)) StopPlay();
        group(g, "Test");
    };

    switch (m_Tab) {
        case RibbonTab::Home: {
            float g = x;
            if (btn(Icon::Duplicate, "Duplicate", false, "Duplicate the selection (Ctrl+D)", edit && sel)) DuplicateSelected();
            if (btn(Icon::Delete, "Delete", false, "Delete the selection (Del)", edit && sel)) DeleteSelected();
            group(g, "Clipboard");
            tools();
            g = x;
            if (btn(Icon::Part, "Part", false, "Insert a part (block)", edit)) SpawnPrimitive("Cube", false);
            if (btn(Icon::Sphere, "Sphere", false, "Insert a sphere", edit)) SpawnPrimitive("Sphere", false);
            if (btn(Icon::Light, "Light", false, "Insert a point light", edit)) SpawnLight(false);
            if (btn(Icon::Script, "Script", false, "New Luau script (attached to the selection)", hasProject)) NewScript(false);
            group(g, "Insert");
            g = x;
            if (btn(Icon::Undo, "Undo", false, "Undo (Ctrl+Z)", edit && !m_UndoStack.empty())) Undo();
            if (btn(Icon::Redo, "Redo", false, "Redo (Ctrl+Y)", edit && !m_RedoStack.empty())) Redo();
            if (btn(Icon::Group, "Group", false, "Group the selection under a new object (Ctrl+G)", edit && sel)) GroupSelected();
            group(g, "Edit");
            test();
            g = x;
            if (btn(Icon::Graphics, "Game", false, "Game graphics settings (exported with the game)", hasProject)) m_ShowGraphics = true;
            if (btn(Icon::Eye, "Viewport", false, "Editor viewport quality (editor only)")) m_ShowViewportQuality = true;
            group(g, "Settings");
            g = x;
            if (btn(Icon::Export, "Export", false, "Export a standalone game", hasProject && edit && !m_Export.Running)) OpenExportDialog();
            group(g, "Publish");
            break;
        }
        case RibbonTab::Model: {
            tools();
            // Snap: toggle + increments
            float g = x;
            if (btn(Icon::Snap, "Snap", m_Settings.Snap, "Snap moves / rotations to increments")) { m_Settings.Snap = !m_Settings.Snap; m_Settings.Save(); }
            const float fx = x + 2, fw = 120;
            r.Text(fx, by + 6, "Move", ui.Style.TextDim, 0.85f);
            ui.DragFloat("snap_move", m_Settings.MoveSnap, fx + 48, by + 3, fw - 48, 22, 0.01f, "%.2f", nullptr, 0.01f, 100.0f);
            r.Text(fx, by + 34, "Rotate", ui.Style.TextDim, 0.85f);
            ui.DragFloat("snap_rotate", m_Settings.RotateSnap, fx + 48, by + 31, fw - 48, 22, 0.5f, "%.0f", nullptr, 1.0f, 180.0f);
            x += fw + 6;
            group(g, "Snap");
            g = x;
            if (btn(Icon::Part, "Part", false, "Insert a part (block)", edit)) SpawnPrimitive("Cube", false);
            if (btn(Icon::Sphere, "Sphere", false, "Insert a sphere", edit)) SpawnPrimitive("Sphere", false);
            if (btn(Icon::Crate, "Crate", false, "Physics crate (falls, can be pushed)", edit)) SpawnPrimitive("Cube", true);
            if (btn(Icon::Ball, "Ball", false, "Physics ball", edit)) SpawnPrimitive("Sphere", true);
            if (btn(Icon::Folder, "Empty", false, "Empty object (use it to group others)", edit)) SpawnEmpty("Folder");
            group(g, "Parts");
            g = x;
            if (btn(Icon::Light, "Point", false, "Point light", edit)) SpawnLight(false);
            if (btn(Icon::Sun, "Sun", false, "Directional light (sun)", edit)) SpawnLight(true);
            if (btn(Icon::Camera, "Camera", false, "Camera at the current view", edit)) SpawnCamera();
            if (btn(Icon::Workspace, "Lighting", m_LightingSelected, "Sky, ambient light, fog and exposure")) { m_Selected = {}; m_LightingSelected = true; }
            group(g, "Lighting");
            g = x;
            if (btn(Icon::Collider, "Colliders", GetScene()->DebugDrawColliders, "Show collision shapes (F1)")) GetScene()->DebugDrawColliders = !GetScene()->DebugDrawColliders;
            if (btn(Icon::Import, "Import", false, "Import a 3D model (.obj / .glb) into the project", edit && hasProject)) ImportModel();
            if (btn(Icon::Open, "Models", false, "Open the project's Models folder", hasProject)) {
                std::error_code ec;
                fs::create_directories(fs::path(m_Project.Directory) / "Models", ec);
                LapisApp::OpenInShell((fs::path(m_Project.Directory) / "Models").string());
            }
            group(g, "Assets");
            break;
        }
        case RibbonTab::Test: {
            test();
            float g = x;
            if (btn(Icon::Collider, "Colliders", GetScene()->DebugDrawColliders, "Show collision shapes (F1)")) GetScene()->DebugDrawColliders = !GetScene()->DebugDrawColliders;
            if (btn(Icon::Stats, "Stats", m_Settings.ShowStats, "FPS / draw call overlay")) m_Settings.ShowStats = !m_Settings.ShowStats;
            if (btn(Icon::Diagnostics, "Diagnose", false, "Run Lapis Diagnostics (GPU + engine checks)")) {
                const std::string exe = (fs::path(LapisApp::ExeDir()) / ("LapisDiagnostics" + fs::path(Packager::DefaultRuntimePath()).extension().string())).string();
                if (!LapisApp::LaunchProcess(exe)) ui.OpenMessage("Diagnostics", "Could not start " + exe);
            }
            group(g, "Debug");
            g = x;
            if (btn(Icon::Export, "Export", false, "Export a standalone game", hasProject && edit && !m_Export.Running)) OpenExportDialog();
            if (btn(Icon::Open, "Exports", false, "Open the export folder")) {
                const std::string dir = m_Project.Export.OutputDir.empty() ? m_ExportRoot.string() : fs::path(m_Project.Export.OutputDir).string();
                std::error_code ec;
                fs::create_directories(dir, ec);
                LapisApp::OpenInShell(dir);
            }
            group(g, "Publish");
            break;
        }
        case RibbonTab::View: {
            float g = x;
            auto toggle = [&](Icon icon, const char* label, bool& flag, const char* tip) {
                if (btn(icon, label, flag, tip)) { flag = !flag; m_Settings.Save(); }
            };
            toggle(Icon::Explorer, "Explorer", m_Settings.ShowExplorer, "Scene tree");
            toggle(Icon::Properties, "Properties", m_Settings.ShowProperties, "Properties of the selection");
            toggle(Icon::Toolbox, "Toolbox", m_Settings.ShowToolbox, "Insert parts, lights and models");
            toggle(Icon::Output, "Output", m_Settings.ShowOutput, "Log output and command bar");
            group(g, "Panels");
            g = x;
            if (btn(Icon::Code, "Scripts", m_ShowCode, "Code editor (Ctrl+E)")) { m_ShowCode = !m_ShowCode; m_Code.SetFocus(m_ShowCode); }
            toggle(Icon::Stats, "Stats", m_Settings.ShowStats, "FPS / draw call overlay");
            if (btn(Icon::Eye, "Quality", false, "Editor viewport quality")) m_ShowViewportQuality = true;
            group(g, "Show");
            g = x;
            if (btn(Icon::Plus, "Larger", false, "Bigger UI")) { m_Settings.UIScale = std::min(3.0f, m_Settings.UIScale + 0.1f); m_Settings.Save(); }
            if (btn(Icon::Close, "Smaller", false, "Smaller UI")) { m_Settings.UIScale = std::max(0.5f, m_Settings.UIScale - 0.1f); m_Settings.Save(); }
            if (btn(Icon::Refresh, "Reset", false, "Reset the panel layout and UI size")) {
                const EditorSettings defaults;
                m_Settings.LeftWidth = defaults.LeftWidth; m_Settings.RightWidth = defaults.RightWidth;
                m_Settings.BottomHeight = defaults.BottomHeight; m_Settings.RightSplit = defaults.RightSplit;
                m_Settings.UIScale = 1.0f;
                m_Settings.ShowExplorer = m_Settings.ShowProperties = m_Settings.ShowToolbox = m_Settings.ShowOutput = true;
                m_Settings.Save();
            }
            group(g, "Layout");
            g = x;
            if (btn(Icon::Info, "Controls", false, "Keyboard and mouse controls")) ShowControls();
            if (btn(Icon::Docs, "Docs", false, "Scripting API documentation")) LapisApp::OpenInShell((FindRepoFolder("Docs") / "Scripting.md").string());
            if (btn(Icon::Logo, "About", false, "About Lapis")) {
                ui.OpenMessage("About Lapis Engine", std::string("Lapis Engine ") + EngineVersion +
                    "\nC++17 game engine: DirectX 12 / OpenGL rendering,\nLuau + Python scripting, rigid body physics.");
            }
            group(g, "Help");
            break;
        }
    }
}

// =============================================================================
// viewport tab strip + overlays
// =============================================================================
void EditorApp::DrawViewportChrome(UIContext& ui) {
    UIRenderer& r = ui.Renderer();
    const float x = m_Viewport.x, w = m_Viewport.z;
    const float y = m_Viewport.y - TabStripHeight;
    r.Rect(x, y, w, TabStripHeight, ui.Style.Background);
    ui.BlockMouse(x, y, w, TabStripHeight);

    auto tab = [&](float& tx, Icon icon, const std::string& label, bool active) {
        const float tw = r.TextWidth(label) + 44;
        const bool hov = ui.IsHovered(tx, y + 3, tw, TabStripHeight - 3);
        r.Rect(tx, y + 3, tw, TabStripHeight - 3, active ? ui.Style.Panel : hov ? ui.Style.HoverFill : ui.Style.Bar, ui.Style.Rounding);
        if (active) r.Rect(tx, y + 3, tw, 2, ui.Style.Accent, 1);
        r.IconImage(icon, tx + 9, y + 8, 16);
        r.Text(tx + 31, y + 3 + (TabStripHeight - 3 - r.LineHeight()) * 0.5f, label, active ? ui.Style.Text : ui.Style.TextDim);
        const bool clicked = hov && ui.MousePressed();
        tx += tw + 3;
        return clicked;
    };
    float tx = x + 4;
    if (tab(tx, Icon::Workspace, GetScene()->GetName(), !m_ShowCode)) { m_ShowCode = false; m_Code.SetFocus(false); }
    if (m_Code.HasDocuments() || m_ShowCode) {
        std::string label = "Scripts";
        if (m_Code.AnyDirty()) label += " *";
        if (tab(tx, Icon::Script, label, m_ShowCode)) { m_ShowCode = true; m_Code.SetFocus(true); }
    }

    if (m_ShowCode) {
        m_Code.Draw(ui, GetWindow(), m_Viewport.x, m_Viewport.y, m_Viewport.z, m_Viewport.w);
        return;
    }
    if (m_Playing) r.RectOutline(m_Viewport.x, m_Viewport.y, m_Viewport.z, m_Viewport.w, {0.2f, 0.8f, 0.35f, 1.0f}, 2.0f);
    if (m_Settings.ShowStats) {
        const RenderStats& s = GetRenderer().GetStats();
        const std::string text = Format("{} FPS   {} draws   {} tris   {} objects", (int)(GetTime().FPS + 0.5f), s.DrawCalls,
                                        s.Triangles, GetScene()->EntityCount());
        const float tw = r.TextWidth(text, 0.9f);
        const float sx = m_Viewport.x + m_Viewport.z - tw - 18, sy = m_Viewport.y + 8;
        r.Rect(sx - 8, sy - 4, tw + 16, r.LineHeight(0.9f) + 8, {0.05f, 0.06f, 0.07f, 0.6f}, 5);
        r.Text(sx, sy, text, {0.85f, 0.95f, 0.85f, 1}, 0.9f);
    }
    // Active tool hint (bottom-left of the viewport).
    if (!m_Playing && GetScene()->GetEntity(m_Selected)) {
        const char* names[] = {"Select", "Move", "Scale", "Rotate"};
        std::string hint = std::string(names[(int)m_GizmoMode]) + (m_Settings.Snap ? "  |  snap on" : "");
        r.Text(m_Viewport.x + 10, m_Viewport.y + m_Viewport.w - r.LineHeight(0.85f) - 8, hint, {1, 1, 1, 0.55f}, 0.85f);
    }
}

// =============================================================================
// status bar
// =============================================================================
void EditorApp::DrawStatusBar(UIContext& ui) {
    UIRenderer& r = ui.Renderer();
    const float w = ui.Width(), h = StatusHeight, y = ui.Height() - h;
    r.Rect(0, y, w, h, m_Playing ? Vec4(0.12f, 0.36f, 0.2f, 1.0f) : ui.Style.Selection * Vec4(0.75f, 0.75f, 0.75f, 1.0f));
    ui.BlockMouse(0, y, w, h);
    std::string left;
    if (m_Playing) left = "PLAYING - F5 or Stop to return to the editor (Esc releases the mouse first)";
    else if (!m_Status.empty()) left = m_Status;
    else left = "Right mouse + WASD: fly   |   Left click: select   |   F5: Play   |   Ctrl+S: Save";
    r.Text(10, y + (h - r.LineHeight(0.9f)) * 0.5f, left, {1, 1, 1, 0.95f}, 0.9f);

    const RHI::DeviceInfo& info = GetDevice().GetInfo();
    std::string right = Format("Lapis {}   |   {}   |   {} FPS", EngineVersion, RHI::APIName(info.Api), (int)(GetTime().FPS + 0.5f));
    float rx = w - r.TextWidth(right, 0.9f) - 10;
    r.Text(rx, y + (h - r.LineHeight(0.9f)) * 0.5f, right, {1, 1, 1, 0.9f}, 0.9f);
    size_t warns, errors;
    { std::lock_guard<std::mutex> lock(m_LogMutex); warns = m_LogWarnings; errors = m_LogErrors; }
    if (warns || errors) {
        const std::string e = std::to_string(errors), wn = std::to_string(warns);
        rx -= r.TextWidth(e, 0.9f) + r.TextWidth(wn, 0.9f) + 70;
        const float ix = rx;
        r.IconImage(Icon::Error, ix, y + 3, 16);
        r.Text(ix + 20, y + (h - r.LineHeight(0.9f)) * 0.5f, e, {1, 1, 1, 0.95f}, 0.9f);
        const float wx = ix + 28 + r.TextWidth(e, 0.9f);
        r.IconImage(Icon::Warning, wx, y + 3, 16);
        r.Text(wx + 20, y + (h - r.LineHeight(0.9f)) * 0.5f, wn, {1, 1, 1, 0.95f}, 0.9f);
        if (ui.IsClicked(ix, y, wx + 40 - ix, h)) { m_Settings.ShowOutput = true; m_OutputFollow = true; }
    }
}

} // namespace LapisEditor
