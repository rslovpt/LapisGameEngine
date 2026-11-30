// Lapis Editor - modal dialogs: editor settings, viewport quality, game
// graphics settings, New Project, and Export Game (settings + packaging job).

#include "EditorApp.h"

#include <algorithm>
#include <cmath>

#include "Lapis/Scripting/Python/PythonScripting.h"

namespace LapisEditor {

namespace {
    struct TemplateInfo { const char* Folder; const char* Name; const char* Description; Icon Ic; };
    const TemplateInfo kTemplates[] = {
        {"FirstPerson", "First Person", "Walk, look and jump in first person. Pushable boxes and a settings menu.", Icon::Camera},
        {"ThirdPerson", "Third Person", "Orbit camera, character that faces its movement, coins, crates.", Icon::Spawn},
        {"Platformer2D", "2D Platformer", "Side-scroller: orthographic camera, enemies, moving platforms, goal.", Icon::Template},
    };

    // Footer buttons of a modal: returns 1 for the primary (right) button, 2 for the secondary.
    int ModalButtons(UIContext& ui, float x, float y, float w, const char* primary, const char* secondary, bool primaryEnabled = true) {
        UIRenderer& r = ui.Renderer();
        const float bw = 110, bh = 30;
        int result = 0;
        const float px = x + w - bw, sx = px - bw - 10;
        if (secondary) {
            const bool hov = ui.IsHovered(sx, y, bw, bh);
            r.Rect(sx, y, bw, bh, hov ? ui.Style.Button * 1.25f : ui.Style.Button, ui.Style.Rounding);
            r.Text(sx + (bw - r.TextWidth(secondary)) * 0.5f, y + (bh - r.LineHeight()) * 0.5f, secondary, ui.Style.Text);
            if (hov && ui.MousePressed()) result = 2;
        }
        const bool hov = primaryEnabled && ui.IsHovered(px, y, bw, bh);
        r.Rect(px, y, bw, bh, !primaryEnabled ? ui.Style.Button : hov ? ui.Style.Hover : ui.Style.Selection, ui.Style.Rounding);
        r.Text(px + (bw - r.TextWidth(primary)) * 0.5f, y + (bh - r.LineHeight()) * 0.5f, primary, primaryEnabled ? Vec4(1.0f) : ui.Style.TextDim);
        if (hov && ui.MousePressed()) result = 1;
        return result;
    }

    bool SmallButton(UIContext& ui, const std::string& label, float x, float y, float w, float h) {
        UIRenderer& r = ui.Renderer();
        const bool hov = ui.IsHovered(x, y, w, h);
        r.Rect(x, y, w, h, hov ? ui.Style.Hover : ui.Style.Button, ui.Style.Rounding);
        r.Text(x + (w - r.TextWidth(label, 0.9f)) * 0.5f, y + (h - r.LineHeight(0.9f)) * 0.5f, label, ui.Style.Text, 0.9f);
        return hov && ui.MousePressed();
    }
}

// =============================================================================
// graphics fields (shared by the viewport quality and game graphics dialogs)
// =============================================================================
bool EditorApp::DrawGraphicsFields(UIContext& ui, GraphicsSettings& gs, GraphicsPanelState& state, float bottom, bool game) {
    const GPUInfo& gpu = GetRenderer().GetGPUInfo();
    const GraphicsAPI api = GetRenderer().GetAPI();
    bool changed = false;

    ui.Label("Preset:", &ui.Style.TextDim);
    ui.SameLine(8);
    for (auto preset : {GraphicsSettings::Preset::Low, GraphicsSettings::Preset::Medium, GraphicsSettings::Preset::High, GraphicsSettings::Preset::Ultra}) {
        if (ui.Button(GraphicsSettings::PresetName(preset), 80)) { gs.ApplyPreset(preset); changed = true; }
        ui.SameLine(4);
    }
    if (ui.Button("Defaults", 80)) { gs = game ? GraphicsSettings::FromPreset(GraphicsSettings::Preset::High) : EditorSettings::DefaultViewport(); changed = true; }
    ui.Spacing(2);

    const std::vector<std::string> tabs = GraphicsSettings::Categories();
    if (ui.Tabs(tabs, state.Tab)) state.Scroll = 0.0f;
    const std::string& category = tabs[Clamp(state.Tab, 0, (int)tabs.size() - 1)];

    const char* help = nullptr;
    ui.BeginScroll(bottom - ui.CursorY() - ui.Style.ItemHeight, state.Scroll);
    if (game && category == "Display") {
        static const u32 sizes[][2] = {{1280, 720}, {1366, 768}, {1600, 900}, {1920, 1080}, {2560, 1440}, {3840, 2160}};
        std::vector<std::string> names;
        int current = 0;
        for (int i = 0; i < 6; ++i) {
            names.push_back(Format("{} x {}", sizes[i][0], sizes[i][1]));
            if (sizes[i][0] == m_Project.Width && sizes[i][1] == m_Project.Height) current = i;
        }
        if (ui.Option("Window size", current, names)) { m_Project.Width = sizes[current][0]; m_Project.Height = sizes[current][1]; changed = true; }
        if (ui.LastItemHovered()) help = "Size of the game window when not fullscreen.";
    }
    for (const auto& f : GraphicsSettings::Fields()) {
        if (category != f.Category) continue;
        if (!game && std::string(f.Key) == "Fullscreen") continue;
        switch (f.Type) {
            case GraphicsSettings::FieldType::Bool: {
                bool v = gs.GetNumber(f) != 0.0f;
                if (ui.Checkbox(f.Label, v)) { gs.SetNumber(f, v ? 1.0f : 0.0f); changed = true; }
                break;
            }
            case GraphicsSettings::FieldType::Float: {
                float v = gs.GetNumber(f);
                std::string display;
                const std::string key = f.Key;
                if (key == "RenderScale" || f.Max <= 2.0f) display = Format("{}%", (int)std::lround(v * 100));
                else display = Format("{} m", (int)std::lround(v));
                if (key == "Gamma" || key == "BloomThreshold") display = Format("{}", std::lround(v * 100) / 100.0f);
                if (key == "Temperature") display = Format("{}", (int)std::lround(v * 100));
                if (key == "RenderScale" && v != 1.0f)
                    display += Format(" ({}x{})", (u32)std::lround(GetRenderer().GetOutputWidth() * v), (u32)std::lround(GetRenderer().GetOutputHeight() * v));
                if (ui.SliderFloat(f.Label, v, f.Min, f.Max, f.Step, display)) { gs.SetNumber(f, v); changed = true; }
                break;
            }
            case GraphicsSettings::FieldType::Int: {
                float v = gs.GetNumber(f);
                if (ui.SliderFloat(f.Label, v, f.Min, f.Max, 1.0f, std::to_string((int)v))) { gs.SetNumber(f, v); changed = true; }
                break;
            }
            case GraphicsSettings::FieldType::Enum: {
                std::vector<std::string> options, reasons;
                std::vector<bool> hidden;
                for (int i = 0; i < (int)f.Options.size(); ++i) {
                    bool hide = false;
                    std::string why = GraphicsSettings::OptionUnavailable(f, i, gpu, api, &hide);
                    if (!why.empty() && !hide) why += game ? " - the game falls back automatically" : " - using the fallback";
                    options.push_back(f.Options[i]);
                    reasons.push_back(why);
                    hidden.push_back(hide);
                }
                int v = (int)gs.GetNumber(f);
                if (ui.Option(f.Label, v, options, reasons, hidden)) { gs.SetNumber(f, (float)v); changed = true; }
                break;
            }
        }
        if (ui.LastItemHovered() && f.Help && *f.Help) help = f.Help;
    }
    if (category == "Frame Generation") {
        ui.Heading("This computer");
        ui.Label("GPU: " + gpu.Name, &ui.Style.TextDim);
        ui.Label(Format("Vendor: {}    Renderer: {}", GPUInfo::VendorString(gpu.Vendor), RHI::APIName(GetDevice().GetInfo().Api)), &ui.Style.TextDim);
        ui.Label(gpu.NVIDIA_RTX ? "NVIDIA RTX detected: DLSS options are shown." : "DLSS options appear only on NVIDIA RTX GPUs.", &ui.Style.TextDim);
        ui.Label("FSR 3 / XeSS / DLSS need their vendor SDKs (planned).", &ui.Style.TextDim);
    }
    ui.EndScroll();
    ui.Label(help ? help : " ", &ui.Style.TextDim);
    return changed;
}

void EditorApp::DrawGameGraphicsDialog(UIContext& ui) {
    float cx, cy;
    const float w = std::min(680.0f, ui.Width() - 40), h = std::min(640.0f, ui.Height() - 40);
    ui.BeginModal("Game Graphics Settings  -  " + m_Project.Name, w, h, cx, cy, Icon::Graphics);
    const float x0 = cx - 16, y0 = cy - 46;   // modal origin (see BeginModal)
    ui.Label("Baked into the exported game as its defaults (project.lapis). Players can change", &ui.Style.TextDim);
    ui.Label("them in-game if your scripts use the Luau Graphics library.", &ui.Style.TextDim);
    if (DrawGraphicsFields(ui, m_Project.Graphics, m_GamePanel, y0 + h - 80, true)) {
        m_Project.Save();
        if (m_Settings.PreviewGameGraphics) ApplyEditorGraphics();
        m_Status = "Game graphics settings saved to project.lapis";
    }
    bool preview = m_Settings.PreviewGameGraphics;
    if (ui.CheckboxAt("preview_game", preview, x0 + 16, y0 + h - 42, 20)) {
        m_Settings.PreviewGameGraphics = preview;
        m_Settings.Save();
        ApplyEditorGraphics();
    }
    ui.Renderer().Text(x0 + 44, y0 + h - 40, "Preview in the editor viewport", ui.Style.Text);
    if (ModalButtons(ui, x0 + 16, y0 + h - 46, w - 32, "Done", nullptr) == 1 || Input::WasKeyPressed(Key::Escape)) m_ShowGraphics = false;
    ui.EndModal();
}

void EditorApp::DrawViewportQualityDialog(UIContext& ui) {
    float cx, cy;
    const float w = std::min(680.0f, ui.Width() - 40), h = std::min(620.0f, ui.Height() - 40);
    ui.BeginModal("Editor Viewport Quality", w, h, cx, cy, Icon::Eye);
    const float x0 = cx - 16, y0 = cy - 46;   // modal origin (see BeginModal)
    ui.Label("Editor only - never exported. Keep it lighter than the game for a fast editor.", &ui.Style.TextDim);
    ui.Label(m_Settings.PreviewGameGraphics ? "Currently previewing the GAME settings (Home > Game)."
                                            : "The game's own quality: Home > Game (Game Graphics Settings).", &ui.Style.TextDim);
    if (DrawGraphicsFields(ui, m_Settings.Viewport, m_ViewportPanel, y0 + h - 56, false)) {
        m_Settings.Save();
        ApplyEditorGraphics();
    }
    if (ModalButtons(ui, x0 + 16, y0 + h - 46, w - 32, "Done", nullptr) == 1 || Input::WasKeyPressed(Key::Escape)) m_ShowViewportQuality = false;
    ui.EndModal();
}

void EditorApp::DrawSettingsDialog(UIContext& ui) {
    float cx, cy;
    const float w = 520, h = 470;
    ui.BeginModal("Editor Settings", w, h, cx, cy, Icon::Settings);
    const float x0 = cx - 16, y0 = cy - 46;   // modal origin (see BeginModal)
    const RHI::DeviceInfo& info = GetDevice().GetInfo();
    ui.Heading("Graphics");
    ui.Label(Format("Running: {}  on  {}", RHI::APIName(info.Api), info.GPUName), &ui.Style.Text);
    {
        const std::vector<std::string> names = {std::string("Auto (") + RHI::APIName(RHI::DefaultAPI()) + ")", "DirectX 12", "DirectX 11", "OpenGL"};
        const std::vector<std::string> values = {"Auto", "DirectX 12", "DirectX 11", "OpenGL"};
        std::vector<std::string> reasons(4);
        if (!RHI::Device::IsCompiledIn(RHI::API::D3D12)) reasons[1] = "Windows only";
        reasons[2] = "DirectX 11 backend coming soon";
        int current = 0;
        for (int i = 0; i < 4; ++i) if (values[i] == m_Settings.GraphicsAPI) current = i;
        if (ui.Option("Graphics API", current, names, reasons)) { m_Settings.GraphicsAPI = values[current]; m_Settings.Save(); }
        if (RHI::ResolveAPIChoice(m_Settings.GraphicsAPI) != info.Api) ui.Label("Restart the editor to switch the graphics API.", &ui.Style.Accent);
    }
    if (ui.Button("Viewport quality...", 180)) { m_ShowViewportQuality = true; m_ShowSettings = false; }
    ui.Heading("Scripting");
    ui.Label(std::string("Python: ") + (Python::IsAvailable() ? Python::Status() : "not loaded"), &ui.Style.TextDim);
    if (!Python::IsAvailable() && ui.Button("Detect Python", 150)) {
        Python::Initialize();
        if (!Python::IsAvailable()) ui.OpenMessage("Python", Python::Status());
    }
    ui.Heading("Interface");
    float scale = m_Settings.UIScale;
    if (ui.SliderFloat("UI size", scale, 0.5f, 2.5f, 0.05f, Format("{}%", (int)std::lround(scale * 100)))) m_Settings.UIScale = scale;
    float speed = m_Settings.CameraSpeed;
    if (ui.SliderFloat("Camera speed", speed, 1.0f, 100.0f, 0.5f, Format("{}", (int)speed))) m_Settings.CameraSpeed = speed;
    bool stats = m_Settings.ShowStats;
    if (ui.Checkbox("Stats overlay", stats)) m_Settings.ShowStats = stats;
    if (ModalButtons(ui, x0 + 16, y0 + std::min(h, ui.Height() - 20) - 46, std::min(w, ui.Width() - 20) - 32, "Done", nullptr) == 1 ||
        Input::WasKeyPressed(Key::Escape)) {
        m_ShowSettings = false;
        m_Settings.Save();
    }
    ui.EndModal();
}

// =============================================================================
// New Project
// =============================================================================
void EditorApp::DrawNewProjectDialog(UIContext& ui) {
    float cx, cy;
    const float w = std::min(640.0f, ui.Width() - 20), h = std::min(470.0f, ui.Height() - 20);
    ui.BeginModal("New Project", w, h, cx, cy, Icon::Plus);
    UIRenderer& r = ui.Renderer();
    const float x0 = cx - 16, y0 = cy - 46;   // modal origin (see BeginModal)
    const float inner = w - 32;

    r.Text(cx, cy, "Template", ui.Style.TextDim, 0.9f);
    cy += 20;
    const int count = (int)(sizeof(kTemplates) / sizeof(kTemplates[0]));
    const float cardW = (inner - (count - 1) * 10) / count, cardH = 120;
    for (int i = 0; i < count; ++i) {
        const float tx = cx + i * (cardW + 10);
        const bool sel = m_NewProjectTemplate == i;
        const bool hov = ui.IsHovered(tx, cy, cardW, cardH);
        r.Rect(tx, cy, cardW, cardH, sel ? ui.Style.Selection * Vec4(1, 1, 1, 0.35f) : hov ? ui.Style.HoverFill * Vec4(1, 1, 1, 2) : ui.Style.PanelAlt, 6);
        r.RectOutline(tx, cy, cardW, cardH, sel ? ui.Style.Accent : ui.Style.FieldBorder, sel ? 2.0f : 1.0f, 6);
        r.IconImage(kTemplates[i].Ic, tx + (cardW - 40) * 0.5f, cy + 10, 40);
        r.Text(tx + (cardW - r.TextWidth(kTemplates[i].Name)) * 0.5f, cy + 56, kTemplates[i].Name, ui.Style.Text);
        // Wrap the description into two short lines.
        std::string desc = kTemplates[i].Description, line1, line2;
        for (size_t p = 0; p < desc.size(); ++p) {
            if (r.TextWidth(desc.substr(0, p), 0.75f) > cardW - 12) {
                const size_t cut = desc.rfind(' ', p);
                line1 = desc.substr(0, cut == std::string::npos ? p : cut);
                line2 = desc.substr(line1.size());
                break;
            }
        }
        if (line1.empty()) line1 = desc;
        while (!line2.empty() && line2[0] == ' ') line2.erase(0, 1);
        while (line2.size() > 3 && r.TextWidth(line2, 0.75f) > cardW - 12) line2 = line2.substr(0, line2.size() - 4) + "..";
        r.Text(tx + 6, cy + 80, line1, ui.Style.TextDim, 0.75f);
        r.Text(tx + 6, cy + 96, line2, ui.Style.TextDim, 0.75f);
        if (hov && ui.MousePressed()) m_NewProjectTemplate = i;
    }
    cy += cardH + 18;

    r.Text(cx, cy + 5, "Name", ui.Style.TextDim, 0.9f);
    ui.InputText("np_name", m_NewProjectName, cx + 90, cy, inner - 90, 26, "MyGame");
    cy += 36;
    r.Text(cx, cy + 5, "Location", ui.Style.TextDim, 0.9f);
    ui.InputText("np_dir", m_NewProjectDir, cx + 90, cy, inner - 90 - 96, 26, "Folder for the project");
    if (SmallButton(ui, "Browse...", cx + inner - 90, cy, 90, 26)) {
        const std::string dir = LapisApp::BrowseForFolder("Choose where to create the project", m_NewProjectDir);
        if (!dir.empty()) m_NewProjectDir = dir;
    }
    cy += 36;
    const std::string safe = Packager::SafeName(m_NewProjectName);
    r.Text(cx, cy, "Creates:  " + (fs::path(m_NewProjectDir) / safe).string(), ui.Style.TextDim, 0.85f);

    const bool valid = !m_NewProjectName.empty() && !m_NewProjectDir.empty();
    const int b = ModalButtons(ui, x0 + 16, y0 + h - 46, w - 32, "Create", "Cancel", valid);
    if (b == 2 || Input::WasKeyPressed(Key::Escape)) m_ShowNewProject = false;
    if (b == 1 && valid) {
        m_ShowNewProject = false;
        CreateProject(kTemplates[m_NewProjectTemplate].Folder, m_NewProjectDir, m_NewProjectName);
    }
    ui.EndModal();
}

// =============================================================================
// Export
// =============================================================================
void EditorApp::OpenExportDialog() {
    if (m_Project.Directory.empty() || m_Export.Running) return;
    if (m_Project.Export.GameName.empty()) m_Project.Export.GameName = m_Project.Name;
    RefreshProjectFiles(true);
    m_ShowExport = true;
}

void EditorApp::DrawExportDialog(UIContext& ui) {
    float cx, cy;
    const float w = std::min(700.0f, ui.Width() - 20), h = std::min(640.0f, ui.Height() - 20);
    ui.BeginModal("Export Game  -  " + m_Project.Name, w, h, cx, cy, Icon::Export);
    UIRenderer& r = ui.Renderer();
    const float x0 = cx - 16, y0 = cy - 46;   // modal origin (see BeginModal)
    const float inner = w - 32, lw = 150, fx = cx + lw, fw = inner - lw;
    ExportSettings& ex = m_Project.Export;
    bool changed = false;
    auto label = [&](const char* text) { r.Text(cx, cy + 5, text, ui.Style.TextDim, 0.9f); };
    auto heading = [&](const char* text) {
        r.Text(cx, cy, text, ui.Style.Accent, 0.95f);
        r.Rect(cx + r.TextWidth(text, 0.95f) + 8, cy + 9, inner - r.TextWidth(text, 0.95f) - 8, 1, ui.Style.Separator);
        cy += 24;
    };

    heading("Game");
    label("Game name");
    changed |= ui.InputText("ex_name", ex.GameName, fx, cy, fw, 26, m_Project.Name);
    cy += 32;
    label("Version");
    changed |= ui.InputText("ex_version", ex.Version, fx, cy, 140, 26, "1.0.0");
    r.Text(fx + 156, cy + 5, "Company", ui.Style.TextDim, 0.9f);
    changed |= ui.InputText("ex_company", ex.Company, fx + 226, cy, fw - 226, 26, "(optional)");
    cy += 32;
    label("Icon (.ico)");
    changed |= ui.InputText("ex_icon", ex.IconPath, fx, cy, fw - 96, 26, "(default icon)");
    if (SmallButton(ui, "Browse...", fx + fw - 90, cy, 90, 26)) {
        const std::string file = LapisApp::OpenFileDialog("Choose the game icon", "Icons", {"*.ico"});
        if (!file.empty()) { ex.IconPath = file; changed = true; }
    }
    cy += 38;

    heading("Platform & output");
    label("Platform");
    {
        const std::vector<std::string> platforms = {"Windows", "Linux", "macOS", "Android"};
        int pi = 0;
        for (int i = 0; i < 4; ++i) if (platforms[i] == ex.Platform) pi = i;
        if (ui.Combo("ex_platform", pi, platforms, fx, cy, 200, 26)) { ex.Platform = platforms[pi]; changed = true; }
        if (ex.Platform != Packager::HostPlatform()) {
            r.IconImage(Icon::Warning, fx + 212, cy + 5, 16);
            r.Text(fx + 234, cy + 6, ex.Platform == "Linux" || ex.Platform == "Windows" ? std::string("Export from a ") + ex.Platform + " PC" : "Coming later",
                   {1.0f, 0.78f, 0.35f, 1}, 0.85f);
        }
    }
    cy += 32;
    label("Output folder");
    std::string outDir = ex.OutputDir.empty() ? Packager::DefaultOutputDir(m_Project, m_ExportRoot.string()) : ex.OutputDir;
    if (ui.InputText("ex_out", outDir, fx, cy, fw - 192, 26)) {
        ex.OutputDir = outDir == Packager::DefaultOutputDir(m_Project, m_ExportRoot.string()) ? "" : outDir;
        changed = true;
    }
    if (SmallButton(ui, "Browse...", fx + fw - 186, cy, 90, 26)) {
        const std::string dir = LapisApp::BrowseForFolder("Choose the folder to export the game into", outDir);
        if (!dir.empty()) { ex.OutputDir = (fs::path(dir) / Packager::SafeName(m_Project.GameName())).string(); changed = true; }
    }
    if (SmallButton(ui, "Default", fx + fw - 90, cy, 90, 26)) { ex.OutputDir.clear(); changed = true; }
    cy += 38;

    heading("Game window");
    label("Startup scene");
    {
        std::vector<std::string> scenes = m_SceneFiles;
        if (std::find(scenes.begin(), scenes.end(), m_Project.StartupScene) == scenes.end()) scenes.push_back(m_Project.StartupScene);
        int si = 0;
        for (int i = 0; i < (int)scenes.size(); ++i) if (scenes[i] == m_Project.StartupScene) si = i;
        if (ui.Combo("ex_scene", si, scenes, fx, cy, fw * 0.6f, 26)) { m_Project.StartupScene = scenes[si]; changed = true; }
    }
    cy += 32;
    label("Window size");
    {
        static const u32 sizes[][2] = {{1280, 720}, {1366, 768}, {1600, 900}, {1920, 1080}, {2560, 1440}, {3840, 2160}};
        std::vector<std::string> names;
        int current = -1;
        for (int i = 0; i < 6; ++i) {
            names.push_back(Format("{} x {}", sizes[i][0], sizes[i][1]));
            if (sizes[i][0] == m_Project.Width && sizes[i][1] == m_Project.Height) current = i;
        }
        if (current < 0) { names.push_back(Format("{} x {}", m_Project.Width, m_Project.Height)); current = (int)names.size() - 1; }
        if (ui.Combo("ex_size", current, names, fx, cy, 170, 26) && current < 6) { m_Project.Width = sizes[current][0]; m_Project.Height = sizes[current][1]; changed = true; }
        bool fs = m_Project.Graphics.Fullscreen;
        if (ui.CheckboxAt("ex_fullscreen", fs, fx + 186, cy + 3, 20)) { m_Project.Graphics.Fullscreen = fs; changed = true; }
        r.Text(fx + 212, cy + 5, "Start fullscreen", ui.Style.Text, 0.9f);
    }
    cy += 32;
    label("Graphics API");
    {
        const std::vector<std::string> names = {"Auto (DirectX 12, falls back to OpenGL)", "DirectX 12", "OpenGL"};
        const std::vector<std::string> values = {"Auto", "DirectX 12", "OpenGL"};
        int ai = 0;
        for (int i = 0; i < 3; ++i) if (values[i] == m_Project.GraphicsAPI) ai = i;
        if (ui.Combo("ex_api", ai, names, fx, cy, fw * 0.75f, 26)) { m_Project.GraphicsAPI = values[ai]; changed = true; }
    }
    cy += 38;

    heading("Options");
    auto check = [&](const char* id, bool& v, const char* text, float ox) {
        if (ui.CheckboxAt(id, v, cx + ox, cy + 3, 20)) changed = true;
        r.Text(cx + ox + 28, cy + 5, text, ui.Style.Text, 0.9f);
    };
    check("ex_console", ex.Console, "Console window (shows the log)", 0);
    check("ex_logs", ex.WriteLogs, "Write log files", inner * 0.5f);
    cy += 28;
    check("ex_clean", ex.CleanOutput, "Clean the output folder first", 0);
    check("ex_dev", ex.ExcludeDevFiles, "Skip dev files (Saved, .blend...)", inner * 0.5f);
    cy += 28;
    check("ex_open", ex.OpenFolder, "Open the folder when done", 0);
    cy += 34;

    const std::string exe = (fs::path(outDir) / (Packager::SafeName(m_Project.GameName()) + fs::path(Packager::DefaultRuntimePath()).extension().string())).string();
    r.Text(cx, cy, "Creates:  " + exe, ui.Style.TextDim, 0.85f);
    if (changed) m_Project.Save();

    const bool canExport = ex.Platform == Packager::HostPlatform() && !m_Export.Running;
    const int b = ModalButtons(ui, x0 + 16, y0 + h - 46, w - 32, "Export", "Cancel", canExport);
    if (b == 2 || (Input::WasKeyPressed(Key::Escape) && !ui.WantsKeyboard())) m_ShowExport = false;
    if (b == 1 && canExport) {
        m_ShowExport = false;
        StartExport();
    }
    ui.EndModal();
}

void EditorApp::StartExport() {
    if (m_Project.Directory.empty() || m_Export.Running) return;
    if (m_Export.Thread.joinable()) m_Export.Thread.join();
    SaveScene();
    m_Project.Save();
    m_Export.Running = true;
    m_Export.Done = false;
    m_Export.Progress = 0.0f;
    m_Export.Snapshot = m_Project;
    const std::string out = m_Project.Export.OutputDir.empty() ? Packager::DefaultOutputDir(m_Project, m_ExportRoot.string()) : m_Project.Export.OutputDir;
    LAPIS_INFO("Exporting '{}' to {}", m_Project.GameName(), out);
    m_Export.Thread = std::thread([this, project = m_Project, out]() {
        auto result = Packager::Package(project, Packager::DefaultRuntimePath(), out,
            [this](float fraction, const std::string& step) {
                m_Export.Progress = fraction;
                std::lock_guard<std::mutex> lock(m_Export.Mutex);
                m_Export.Step = step;
            });
        std::lock_guard<std::mutex> lock(m_Export.Mutex);
        m_Export.Result = std::move(result);
        m_Export.Done = true;
    });
}

void EditorApp::UpdateExport(UIContext& ui) {
    if (!m_Export.Running) return;
    if (m_Export.Done) {
        m_Export.Thread.join();
        m_Export.Running = false;
        Packager::Result result;
        { std::lock_guard<std::mutex> lock(m_Export.Mutex); result = m_Export.Result; }
        const Project& p = m_Export.Snapshot;
        if (result.Ok) {
            std::string warnings;
            for (const auto& m : result.Messages) if (m.rfind("warning", 0) == 0) warnings += "\n" + m;
            ui.OpenMessage("Export Game", "Exported '" + p.GameName() + "' " + p.Export.Version + " (" + std::to_string(result.FilesCopied) +
                " content files).\n\n" + result.ExePath + "\n\nDouble-click the .exe to play." + warnings);
            LAPIS_INFO("Export finished: {}", result.ExePath);
            if (p.Export.OpenFolder) LapisApp::OpenInShell(result.OutputDir);
        } else {
            std::string text = "Export failed:\n";
            for (size_t i = 0; i < result.Errors.size() && i < 8; ++i) text += "  - " + result.Errors[i] + "\n";
            for (const auto& e : result.Errors) LAPIS_ERROR("Export: {}", e);
            ui.OpenMessage("Export Game", text);
        }
        return;
    }
    std::string step;
    { std::lock_guard<std::mutex> lock(m_Export.Mutex); step = m_Export.Step; }
    ui.ProgressDialog("Exporting '" + m_Export.Snapshot.GameName() + "'", step, m_Export.Progress);
}

} // namespace LapisEditor
