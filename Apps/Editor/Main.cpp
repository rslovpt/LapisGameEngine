// Lapis Editor - entry point, lifecycle, editor camera, gizmos, picking,
// play mode, projects and editing operations. See EditorApp.h for the layout.
//
// Usage: LapisEditor [--project <dir>] [--frames N] [--screenshot f.bmp] [--api name]

#include "EditorApp.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <functional>
#include <optional>

#include "Lapis/Assets/GltfLoader.h"
#include "Lapis/Runtime/EntryPoint.h"
#include "Lapis/Scripting/Python/PythonScripting.h"

#include "luacode.h"

namespace LapisEditor {

// =============================================================================
// settings
// =============================================================================
fs::path EditorSettings::File() { return fs::path(LapisApp::ExeDir()) / "LapisEditor.ini"; }

GraphicsSettings EditorSettings::DefaultViewport() {
    GraphicsSettings g = GraphicsSettings::FromPreset(GraphicsSettings::Preset::Medium);
    g.Fullscreen = false;
    return g;
}

void EditorSettings::Load() {
    std::ifstream in(File());
    std::string line;
    auto toF = [](const std::string& v, float def) { return ParseNumberOr(v, def); };
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const size_t eq = line.find('=');
        if (eq == std::string::npos || line[0] == '#') continue;
        const std::string k = line.substr(0, eq), v = line.substr(eq + 1);
        if (k == "LastProject") LastProject = v;
        else if (k == "Recent") { if (!v.empty() && RecentProjects.size() < 10) RecentProjects.push_back(v); }
        else if (k.rfind("Viewport.", 0) == 0) {
            std::string value = v;
            const size_t hash = value.find('#');
            if (hash != std::string::npos) value = value.substr(0, hash);
            while (!value.empty() && std::isspace((unsigned char)value.back())) value.pop_back();
            Viewport.Set(k.substr(9), value);
        }
        else if (k == "PreviewGameGraphics") PreviewGameGraphics = v == "1";
        else if (k == "GraphicsAPI") GraphicsAPI = v;
        else if (k == "PerfPromptShown") PerfPromptShown = v == "1";
        else if (k == "VSync") Viewport.VSync = v == "1";   // older ini files
        else if (k == "ShowStats") ShowStats = v == "1";
        else if (k == "ShowExplorer" || k == "ShowHierarchy") ShowExplorer = v == "1";
        else if (k == "ShowProperties" || k == "ShowInspector") ShowProperties = v == "1";
        else if (k == "ShowToolbox") ShowToolbox = v == "1";
        else if (k == "ShowOutput") ShowOutput = v == "1";
        else if (k == "CameraSpeed") CameraSpeed = Clamp(toF(v, CameraSpeed), 1.0f, 100.0f);
        else if (k == "UIScale") UIScale = Clamp(toF(v, UIScale), 0.5f, 3.0f);
        else if (k == "LeftWidth") LeftWidth = Clamp(toF(v, LeftWidth), 150.0f, 600.0f);
        else if (k == "RightWidth") RightWidth = Clamp(toF(v, RightWidth), 200.0f, 700.0f);
        else if (k == "BottomHeight") BottomHeight = Clamp(toF(v, BottomHeight), 80.0f, 600.0f);
        else if (k == "RightSplit") RightSplit = Clamp(toF(v, RightSplit), 0.15f, 0.85f);
        else if (k == "Snap") Snap = v == "1";
        else if (k == "MoveSnap") MoveSnap = Clamp(toF(v, MoveSnap), 0.01f, 100.0f);
        else if (k == "RotateSnap") RotateSnap = Clamp(toF(v, RotateSnap), 1.0f, 180.0f);
    }
}

void EditorSettings::Save() const {
    std::ofstream out(File());
    out << "LastProject=" << LastProject << "\n";
    for (const auto& r : RecentProjects) out << "Recent=" << r << "\n";
    out << "GraphicsAPI=" << GraphicsAPI << "\nPerfPromptShown=" << PerfPromptShown
        << "\nPreviewGameGraphics=" << PreviewGameGraphics << "\nShowStats=" << ShowStats
        << "\nShowExplorer=" << ShowExplorer << "\nShowProperties=" << ShowProperties << "\nShowToolbox=" << ShowToolbox
        << "\nShowOutput=" << ShowOutput << "\nCameraSpeed=" << CameraSpeed << "\nUIScale=" << UIScale
        << "\nLeftWidth=" << LeftWidth << "\nRightWidth=" << RightWidth << "\nBottomHeight=" << BottomHeight << "\nRightSplit=" << RightSplit
        << "\nSnap=" << Snap << "\nMoveSnap=" << MoveSnap << "\nRotateSnap=" << RotateSnap << "\n";
    out << "# Editor viewport quality (editor only - not exported)\n";
    Viewport.Serialize(out, "Viewport.");
}

void EditorSettings::AddRecent(const std::string& dir) {
    RecentProjects.erase(std::remove(RecentProjects.begin(), RecentProjects.end(), dir), RecentProjects.end());
    RecentProjects.insert(RecentProjects.begin(), dir);
    if (RecentProjects.size() > 10) RecentProjects.resize(10);
}

fs::path FindRepoFolder(const char* name) {
    const fs::path exe = LapisApp::ExeDir();
    for (const char* rel : {"..", "../..", "../../..", "."}) {
        const fs::path p = (exe / rel / name).lexically_normal();
        std::error_code ec;
        if (fs::is_directory(p, ec)) return p;
    }
    return (exe / ".." / name).lexically_normal();
}

// =============================================================================
// lifecycle
// =============================================================================
EditorApp::EditorApp(const ApplicationSpec& spec, EditorSettings settings, std::string projectDir)
    : Application(spec), m_Settings(std::move(settings)), m_StartProject(std::move(projectDir)) {}

bool EditorApp::OnInit() {
    Mesh::SetRetainGeometry(true);   // exact (per-triangle) picking in the viewport
    // Output panel: keep the last 2000 log lines (logs can come from worker threads).
    m_LogListener = Log::AddListener([this](LogLevel level, const std::string& msg) {
        std::lock_guard<std::mutex> lock(m_LogMutex);
        m_Log.push_back({level, msg});
        if (level == LogLevel::Warn) ++m_LogWarnings;
        if (level >= LogLevel::Error) ++m_LogErrors;
        while (m_Log.size() > 2000) m_Log.pop_front();
    });

    m_ProjectsRoot = FindRepoFolder("Projects");
    m_TemplatesRoot = FindRepoFolder("Templates");
    m_ExportRoot = FindRepoFolder("Export");
    m_NewProjectDir = m_ProjectsRoot.string();
    if (!OpenProject(m_StartProject)) NewUntitledScene();
    ApplyEditorGraphics();

    if (!GetAPIFallbackReason().empty())
        GetUI().OpenMessage("Graphics", GetAPIFallbackReason() + "\n\nLapis is using " + RHI::APIName(GetDevice().GetInfo().Api) +
                                            ".\nYou can choose the graphics API in File > Settings.");

    // Built-in code editor: compile-check Luau on save (errors mark the line).
    m_Code.Validate = [](const std::string& path, const std::string& source) -> std::string {
        if (FileSystem::ExtensionOf(path) != ".luau") return {};
        size_t size = 0;
        const MallocPtr<char> bc(luau_compile(source.data(), source.size(), nullptr, &size));
        std::string err;
        if (bc && size > 0 && bc.get()[0] == 0) err = std::string(bc.get() + 1, size - 1);
        if (!err.empty() && err[0] == ':') err = err.substr(1);
        return err;
    };
    m_Code.OnSaved = [this](const std::string& path) {
        m_Status = "Saved " + fs::path(path).filename().string() + (m_Playing ? " - hot-reloading" : "");
    };
    LAPIS_INFO("Lapis Editor {} ready", EngineVersion);
    return true;
}

void EditorApp::OnShutdown() {
    if (m_Export.Thread.joinable()) m_Export.Thread.join();
    m_Assets.reset();          // GPU assets go before the device does
    m_History.Clear();
    if (m_LogListener >= 0) Log::RemoveListener(m_LogListener);
    m_LogListener = -1;
    m_Settings.Save();
}

const CameraView* EditorApp::GetCameraOverride() {
    if (m_Playing && GetScene() && GetScene()->GetPrimaryCameraEntity()) return nullptr;
    return &m_EditorView;
}

void EditorApp::OnScriptGraphics(const GraphicsSettings& settings) {
    GraphicsSettings g = settings;
    g.Fullscreen = false;          // a game's settings menu must not take over the editor
    ApplyGraphicsSettings(g);
    m_Status = "A script changed the graphics settings (restored when play stops)";
}

void EditorApp::ApplyEditorGraphics() {
    GraphicsSettings g = m_Settings.PreviewGameGraphics && !m_Project.Directory.empty() ? m_Project.Graphics : m_Settings.Viewport;
    g.Fullscreen = false;
    ApplyGraphicsSettings(g);
}

// =============================================================================
// per frame
// =============================================================================
void EditorApp::OnUpdate(float dt) {
    CheckPerformance(dt);
    UIContext& ui = GetUI();
    const bool typing = (m_ShowCode && m_Code.HasFocus()) || ui.WantsKeyboard();
    const bool modal = ui.ModalActive() || ui.IsMessageOpen();
    UpdateEditorCamera(typing || modal ? 0.0f : dt);

    const bool ctrl = Input::IsKeyDown(Key::Control);
    if (Input::WasKeyPressed(Key::F5) && !modal) TogglePlay();
    if (ctrl && Input::WasKeyPressed(Key::E) && !ui.WantsKeyboard()) { m_ShowCode = !m_ShowCode; m_Code.SetFocus(m_ShowCode); }
    if (typing || modal) return;

    if (m_Playing && Input::WasKeyPressed(Key::Escape) && !GetWindow().IsCursorLocked()) StopPlay();
    if (!m_Playing) {
        if (ctrl && Input::WasKeyPressed(Key::S)) SaveScene();
        if (ctrl && Input::GetKeyPresses(Key::Z)) { if (Input::IsKeyDown(Key::Shift)) Redo(); else Undo(); }
        if (ctrl && Input::GetKeyPresses(Key::Y)) Redo();
        if (ctrl && Input::WasKeyPressed(Key::D)) DuplicateSelected();
        if (ctrl && Input::WasKeyPressed(Key::G)) GroupSelected();
        if (Input::WasKeyPressed(Key::Delete)) DeleteSelected();
        if (Input::WasKeyPressed(Key::F) && !ctrl) FocusSelected();
        if (!ctrl && !m_Flying && !Input::IsMouseDown(MouseButton::Right)) {   // Unreal's tool keys
            if (Input::WasKeyPressed(Key::Q)) m_GizmoMode = GizmoMode::Select;
            if (Input::WasKeyPressed(Key::W)) m_GizmoMode = GizmoMode::Move;
            if (Input::WasKeyPressed(Key::E)) m_GizmoMode = GizmoMode::Rotate;
            if (Input::WasKeyPressed(Key::R)) m_GizmoMode = GizmoMode::Scale;
        }
        if (ctrl && Input::WasKeyPressed(Key::D1)) m_GizmoMode = GizmoMode::Select;
        if (ctrl && Input::WasKeyPressed(Key::D2)) m_GizmoMode = GizmoMode::Move;
        if (ctrl && Input::WasKeyPressed(Key::D3)) m_GizmoMode = GizmoMode::Scale;
        if (ctrl && Input::WasKeyPressed(Key::D4)) m_GizmoMode = GizmoMode::Rotate;
        if (Input::WasKeyPressed(Key::F2) && GetScene()->GetEntity(m_Selected)) {
            m_RenameEntity = m_Selected;
            m_RenameText = GetScene()->GetEntity(m_Selected).GetName();
        }
    }
    if (Input::WasKeyPressed(Key::F1)) GetScene()->DebugDrawColliders = !GetScene()->DebugDrawColliders;

    if (!m_Playing && !m_ShowCode) UpdateGizmo();
    if (!m_Playing && !m_ShowCode && m_GizmoAxis < 0 && Input::WasMousePressed(MouseButton::Left) && !ui.WantsMouse() && MouseInViewport())
        PickAtMouse();
}

void EditorApp::OnRender() {
    if (m_Playing) return;
    GetScene()->GetRegistry().Each<LightComponent, TransformComponent>([&](EntityID, LightComponent& l, TransformComponent& t) {
        if (l.Type != LightType::Point) return;
        const Vec3 c = Normalize(l.Color) * 1.2f;
        GetRenderer().DrawWireSphere(t.WorldPosition(), 0.25f, {c.x, c.y, c.z, 1});
    });
    Entity e = GetScene()->GetEntity(m_Selected);
    if (!e) return;
    Renderer& r = GetRenderer();
    if (auto* mr = e.TryGet<MeshRendererComponent>(); mr && mr->MeshAsset)
        r.DrawAABB(mr->MeshAsset->GetBounds().Transformed(e.Transform().World), {1.0f, 0.6f, 0.1f, 1.0f});
    if (m_GizmoMode != GizmoMode::Select) DrawGizmo(r, e);
    if (auto* l = e.TryGet<LightComponent>(); l && l->Type == LightType::Point)
        r.DrawWireSphere(e.Transform().WorldPosition(), 0.3f, {1, 1, 0.3f, 1});
}

void EditorApp::CheckPerformance(float dt) {
    if (m_Settings.PerfPromptShown || m_Playing || GetDevice().GetInfo().Api == RHI::API::OpenGL) return;
    m_PerfTime += dt;
    ++m_PerfFrames;
    if (m_PerfTime < 6.0f) return;
    const float fps = m_PerfFrames / m_PerfTime;
    m_PerfTime = 0.0f;
    m_PerfFrames = 0;
    if (fps >= 20.0f) return;
    m_Settings.PerfPromptShown = true;
    m_Settings.Save();
    GetUI().OpenMessage("Performance",
                        Format("The editor is running at about {} FPS with {} on this PC.\n\n"
                               "If that feels too slow, switch to OpenGL in File > Settings > Graphics API\n"
                               "(DirectX 11 is coming), or lower View > Viewport Quality.",
                               (int)fps, RHI::APIName(GetDevice().GetInfo().Api)));
}

void EditorApp::ShowControls() {
    GetUI().OpenMessage("Editor controls",
        "Viewport:  hold Right Mouse + move = look,  WASD = move,  Q / E = down / up\n"
        "           Shift = fast,  mouse wheel = fly speed,  Left click = select\n"
        "Tools:     Ctrl+1 Select, Ctrl+2 Move, Ctrl+3 Scale, Ctrl+4 Rotate (hold Ctrl while dragging = snap)\n"
        "Keys:      F5 = Play / Stop,  Ctrl+S = Save,  Ctrl+D = Duplicate,  Del = Delete,\n"
        "           F = Focus,  F2 = Rename,  Ctrl+G = Group,  F1 = collider view,  Ctrl+E = code editor\n"
        "Explorer:  drag an object onto another to parent it (onto Workspace to unparent),\n"
        "           double-click to rename, right-click for more\n"
        "Properties: drag a number left/right to change it, click it to type\n"
        "Code:      Ctrl+S save (hot-reloads while playing), Ctrl+Z / Ctrl+Y, Tab / Shift+Tab\n"
        "Play mode: the game's own controls apply; Esc releases the mouse, Esc again stops.");
}

// =============================================================================
// editor camera + picking
// =============================================================================
bool EditorApp::MouseInViewport() const {
    const float s = const_cast<EditorApp*>(this)->GetUIScale();
    const Vec2 m = Input::GetMousePosition() / s;
    return m.x >= m_Viewport.x && m.y >= m_Viewport.y && m.x < m_Viewport.x + m_Viewport.z && m.y < m_Viewport.y + m_Viewport.w;
}

void EditorApp::UpdateEditorCamera(float dt) {
    const bool flying = !m_Playing || !GetScene()->GetPrimaryCameraEntity();
    if (flying) {
        const bool rmb = Input::IsMouseDown(MouseButton::Right);
        if (rmb && !m_Flying && Input::WasMousePressed(MouseButton::Right) && !GetUI().WantsMouse() && MouseInViewport() && dt > 0.0f) {
            m_Flying = true;
            GetWindow().SetCursorLocked(true);
        }
        if (!rmb && m_Flying) { m_Flying = false; GetWindow().SetCursorLocked(false); }
        if (m_Flying) {
            const Vec2 d = Input::GetMouseDelta();
            m_Yaw -= d.x * 0.12f;
            m_Pitch = Clamp(m_Pitch - d.y * 0.12f, -89.0f, 89.0f);
            const float scroll = Input::GetScrollDelta();
            if (scroll != 0) m_Settings.CameraSpeed = Clamp(m_Settings.CameraSpeed * (1.0f + scroll * 0.15f), 1.0f, 100.0f);
        }
        // Keyboard movement works any time; Ctrl is reserved for shortcuts.
        if (dt > 0.0f && !Input::IsKeyDown(Key::Control) && !GetUI().IsMessageOpen()) {
            const Quat rot = Quat::FromEuler({Radians(m_Pitch), Radians(m_Yaw), 0});
            Vec3 move(0.0f);
            if (Input::IsKeyDown(Key::W) || Input::IsKeyDown(Key::Up))    move += rot * Vec3::Forward();
            if (Input::IsKeyDown(Key::S) || Input::IsKeyDown(Key::Down))  move -= rot * Vec3::Forward();
            if (Input::IsKeyDown(Key::D) || Input::IsKeyDown(Key::Right)) move += rot * Vec3::Right();
            if (Input::IsKeyDown(Key::A) || Input::IsKeyDown(Key::Left))  move -= rot * Vec3::Right();
            if (Input::IsKeyDown(Key::E)) move += Vec3::Up();
            if (Input::IsKeyDown(Key::Q)) move -= Vec3::Up();
            if (LengthSq(move) > 0) m_CamPos += Normalize(move) * m_Settings.CameraSpeed * (Input::IsKeyDown(Key::Shift) ? 3.0f : 1.0f) * dt;
        }
    }
    const Quat rot = Quat::FromEuler({Radians(m_Pitch), Radians(m_Yaw), 0});
    const Mat4 world = ComposeTRS(m_CamPos, rot, Vec3(1.0f));
    m_EditorView.View = Inverse(world);
    const float aspect = m_Viewport.w > 1.0f ? m_Viewport.z / m_Viewport.w : GetWindow().GetAspect();
    m_EditorView.Projection = Perspective(Radians(65.0f), aspect, 0.1f, 2000.0f);
    m_EditorView.Position = m_CamPos;
}

float EditorApp::GizmoSize(const Vec3& at) const { return std::max(0.5f, Distance(m_CamPos, at) * 0.15f); }

bool EditorApp::ToScreen(const Vec3& p, Vec2& out) const {
    const Vec4 c = m_EditorView.ViewProjection() * Vec4(p, 1.0f);
    if (c.w <= 0.01f) return false;
    const float s = const_cast<EditorApp*>(this)->GetUIScale();
    out = {(m_Viewport.x + (c.x / c.w * 0.5f + 0.5f) * m_Viewport.z) * s,
           (m_Viewport.y + (1.0f - (c.y / c.w * 0.5f + 0.5f)) * m_Viewport.w) * s};
    return true;
}

Ray EditorApp::MouseRay() const {
    const float s = const_cast<EditorApp*>(this)->GetUIScale();
    const Vec2 m = Input::GetMousePosition() / s;
    const float nx = (m.x - m_Viewport.x) / std::max(m_Viewport.z, 1.0f) * 2.0f - 1.0f;
    const float ny = 1.0f - (m.y - m_Viewport.y) / std::max(m_Viewport.w, 1.0f) * 2.0f;
    const Mat4 inv = Inverse(m_EditorView.ViewProjection());
    const Vec3 nearP = inv.TransformPoint({nx, ny, -1.0f});
    const Vec3 farP = inv.TransformPoint({nx, ny, 1.0f});
    return Ray{nearP, Normalize(farP - nearP)};
}

int EditorApp::HoveredAxis(const Vec3& origin, float size) const {
    Vec2 o;
    if (!ToScreen(origin, o)) return -1;
    const Vec2 m = Input::GetMousePosition();
    int best = -1;
    float bestDist = 10.0f * const_cast<EditorApp*>(this)->GetWindow().GetContentScale();
    for (int a = 0; a < 3; ++a) {
        Vec3 dir(0.0f); dir[a] = 1.0f;
        Vec2 tip;
        if (!ToScreen(origin + dir * size, tip)) continue;
        const Vec2 seg = tip - o;
        const float len2 = Dot(seg, seg);
        if (len2 < 1.0f) continue;
        const float t = Clamp(Dot(m - o, seg) / len2, 0.0f, 1.0f);
        const float d = Length(m - (o + seg * t));
        if (d < bestDist) { bestDist = d; best = a; }
    }
    return best;
}

void EditorApp::UpdateGizmo() {
    Entity e = GetScene()->GetEntity(m_Selected);
    if (!e || m_GizmoMode == GizmoMode::Select) { m_GizmoAxis = -1; m_GizmoHover = -1; return; }
    GetScene()->UpdateTransforms();
    auto& t = e.Transform();
    const Vec3 origin = t.WorldPosition();
    const float size = GizmoSize(origin);
    m_GizmoHover = GetUI().WantsMouse() || !MouseInViewport() ? -1 : HoveredAxis(origin, size);

    if (m_GizmoAxis < 0 && m_GizmoHover >= 0 && Input::WasMousePressed(MouseButton::Left)) {
        RecordUndo();
        m_GizmoAxis = m_GizmoHover;
        m_GizmoLastMouse = Input::GetMousePosition();
        m_GizmoAccum = 0.0f;
        m_GizmoStartValue = m_GizmoMode == GizmoMode::Move ? t.Position[m_GizmoAxis]
                          : m_GizmoMode == GizmoMode::Scale ? t.Scale[m_GizmoAxis] : t.GetEulerDegrees()[m_GizmoAxis];
    }
    if (m_GizmoAxis >= 0 && !Input::IsMouseDown(MouseButton::Left)) { m_GizmoAxis = -1; return; }
    if (m_GizmoAxis < 0) return;

    Vec3 dir(0.0f); dir[m_GizmoAxis] = 1.0f;
    Vec2 o, tip;
    if (!ToScreen(origin, o) || !ToScreen(origin + dir * size, tip)) return;
    const Vec2 screenAxis = tip - o;
    const float pixelsPerUnit = std::max(Length(screenAxis) / size, 1e-3f);
    const Vec2 mouse = Input::GetMousePosition();
    const float along = Dot(mouse - m_GizmoLastMouse, Normalize(screenAxis)) / pixelsPerUnit;
    m_GizmoLastMouse = mouse;
    const bool snap = m_Settings.Snap || Input::IsKeyDown(Key::Control);
    auto snapped = [&](float value, float step) { return snap && step > 0.0f ? std::round(value / step) * step : value; };

    switch (m_GizmoMode) {
        case GizmoMode::Move:
            m_GizmoAccum += along;
            t.Position[m_GizmoAxis] = m_GizmoStartValue + snapped(m_GizmoAccum, m_Settings.MoveSnap);
            break;
        case GizmoMode::Rotate: {
            m_GizmoAccum += along * 45.0f;
            Vec3 euler = t.GetEulerDegrees();
            euler[m_GizmoAxis] = m_GizmoStartValue + snapped(m_GizmoAccum, m_Settings.RotateSnap);
            t.SetEulerDegrees(euler);
            m_EulerEntity = {};    // Properties re-reads the angles
            break;
        }
        case GizmoMode::Scale:
            m_GizmoAccum += along;
            t.Scale[m_GizmoAxis] = std::max(0.05f, m_GizmoStartValue + snapped(m_GizmoAccum, 0.25f));
            break;
        case GizmoMode::Select: break;
    }
    t.PrevPosition = t.Position;
}

void EditorApp::DrawGizmo(Renderer& r, Entity e) {
    const Vec3 origin = e.Transform().WorldPosition();
    const float size = GizmoSize(origin);
    const Vec4 colors[3] = {{1, 0.25f, 0.25f, 1}, {0.3f, 1, 0.3f, 1}, {0.35f, 0.55f, 1, 1}};
    for (int a = 0; a < 3; ++a) {
        Vec3 dir(0.0f); dir[a] = 1.0f;
        const bool hot = a == m_GizmoAxis || (m_GizmoAxis < 0 && a == m_GizmoHover);
        const Vec4 c = hot ? Vec4(1, 1, 0.3f, 1) : colors[a];
        const Vec3 tip = origin + dir * size;
        r.DrawLine(origin, tip, c);
        const float hs = size * 0.08f;
        if (m_GizmoMode == GizmoMode::Move) {
            Vec3 side(0.0f); side[(a + 1) % 3] = 1.0f;
            Vec3 side2(0.0f); side2[(a + 2) % 3] = 1.0f;
            for (const Vec3& s : {side, -side, side2, -side2}) r.DrawLine(tip, tip - dir * hs * 2.0f + s * hs, c);
        } else if (m_GizmoMode == GizmoMode::Scale) {
            r.DrawAABB(AABB::FromCenterExtents(tip, Vec3(hs)), c);
        } else {
            r.DrawWireSphere(tip, hs, c);
        }
    }
}

void EditorApp::PickAtMouse() {
    const Ray ray = MouseRay();
    Scene& scene = *GetScene();
    scene.UpdateTransforms();
    EntityID best;
    float bestT = 1e30f;
    scene.GetRegistry().Each<MeshRendererComponent, TransformComponent>([&](EntityID id, MeshRendererComponent& mr, TransformComponent& t) {
        if (!mr.MeshAsset || !mr.Visible) return;
        float hit = 0;
        if (!RayIntersectsAABB(ray, mr.MeshAsset->GetBounds().Transformed(t.World), hit) || hit >= bestT) return;
        // Exact: the ray against the triangles, in the object's space (an
        // affine transform keeps the ray parameter = world distance).
        if (mr.MeshAsset->HasGeometry()) {
            const Mat4 inv = Inverse(t.World);
            if (!mr.MeshAsset->Raycast(inv.TransformPoint(ray.Origin), inv.TransformDirection(ray.Direction), hit)) return;
        }
        if (hit < bestT) { bestT = hit; best = id; }
    });
    scene.GetRegistry().Each<TransformComponent>([&](EntityID id, TransformComponent& t) {
        if (!scene.GetRegistry().Has<LightComponent>(id) && !scene.GetRegistry().Has<CameraComponent>(id)) return;
        // Skip the icon the view sits in (the editor camera starts at the level's camera).
        if (Distance(ray.Origin, t.WorldPosition()) < 0.5f) return;
        float hit = 0;
        if (RayIntersectsSphere(ray, Sphere{t.WorldPosition(), 0.4f}, hit) && hit < bestT) { bestT = hit; best = id; }
    });
    Select(best);
}

void EditorApp::FocusSelected() {
    Entity e = GetScene()->GetEntity(m_Selected);
    if (!e) return;
    GetScene()->UpdateTransforms();
    float dist = 6.0f;
    if (auto* mr = e.TryGet<MeshRendererComponent>(); mr && mr->MeshAsset) {
        const AABB b = mr->MeshAsset->GetBounds().Transformed(e.Transform().World);
        dist = std::max(3.0f, Length(b.Max - b.Min) * 1.2f);
    }
    const Vec3 target = e.Transform().WorldPosition();
    const Quat rot = Quat::FromEuler({Radians(m_Pitch), Radians(m_Yaw), 0});
    m_CamPos = target - (rot * Vec3::Forward()) * dist;
}

void EditorApp::ResetEditorCamera() {
    m_CamPos = {0, 5, 14};
    m_Yaw = 0;
    m_Pitch = -15;
    if (Entity cam = GetScene()->GetPrimaryCameraEntity()) {
        GetScene()->UpdateTransforms();
        m_CamPos = cam.Transform().WorldPosition();
        const Vec3 f = Normalize(cam.Transform().World.TransformDirection(Vec3::Forward()));
        m_Yaw = Degrees(std::atan2(-f.x, -f.z));
        m_Pitch = Degrees(std::asin(Clamp(f.y, -1.0f, 1.0f)));
    }
}

// =============================================================================
// undo / play mode
// =============================================================================
void UndoHistory::Record(std::string snapshot) {
    for (const std::string& s : m_Redo) m_Bytes -= s.size();
    m_Redo.clear();
    m_Bytes += snapshot.size();
    m_Undo.push_back(std::move(snapshot));
    Trim();
}

std::string UndoHistory::Undo(std::string current) {
    std::string restore = std::move(m_Undo.back());
    m_Undo.pop_back();
    m_Bytes += current.size();
    m_Bytes -= restore.size();
    m_Redo.push_back(std::move(current));
    Trim();
    return restore;
}

std::string UndoHistory::Redo(std::string current) {
    std::string restore = std::move(m_Redo.back());
    m_Redo.pop_back();
    m_Bytes += current.size();
    m_Bytes -= restore.size();
    m_Undo.push_back(std::move(current));
    Trim();
    return restore;
}

void UndoHistory::Trim() {
    // Drop the oldest undo steps first; always keep the most recent one.
    while (m_Undo.size() > 1 && (m_Undo.size() > MaxSteps || m_Bytes > MaxBytes)) {
        m_Bytes -= m_Undo.front().size();
        m_Undo.pop_front();
    }
}

void EditorApp::RecordUndo() {
    if (m_Playing) return;
    m_History.Record(SceneSerializer::Serialize(*GetScene()));
    m_Dirty = true;     // every edit records undo first
}

void EditorApp::RestoreSnapshot(const std::string& text) {
    const std::string selectedName = GetScene()->GetEntity(m_Selected) ? GetScene()->GetEntity(m_Selected).GetName() : "";
    auto scene = MakeScene();
    SceneSerializer::Deserialize(*scene, text);
    SetScene(scene);
    m_Selected = {};
    m_EulerEntity = {};
    m_RenameEntity = {};
    if (!selectedName.empty()) if (Entity e = scene->FindEntityByName(selectedName)) m_Selected = e.GetID();
}

void EditorApp::Undo() {
    if (m_Playing || !m_History.CanUndo()) return;
    RestoreSnapshot(m_History.Undo(SceneSerializer::Serialize(*GetScene())));
    m_Dirty = true;
    m_Status = "Undo";
}

void EditorApp::Redo() {
    if (m_Playing || !m_History.CanRedo()) return;
    RestoreSnapshot(m_History.Redo(SceneSerializer::Serialize(*GetScene())));
    m_Dirty = true;
    m_Status = "Redo";
}

void EditorApp::StartPlay() {
    if (m_Playing) return;
    m_Snapshot = SceneSerializer::Serialize(*GetScene());
    m_Playing = true;
    m_ShowCode = false;
    m_Status.clear();
    GetUI().CloseMenus();
    GetUI().ClearFocus();
    if (m_Flying) { m_Flying = false; GetWindow().SetCursorLocked(false); }
    GetScene()->OnStart();
    if (!m_Project.MainScript.empty()) GetScene()->GetScripts().RunFile(m_Project.MainScript);
    LAPIS_INFO("Editor: Play");
}

void EditorApp::StopPlay() {
    if (!m_Playing) return;
    const size_t scriptErrors = GetScene()->GetRegistry().Count<LuauScriptComponent>() > 0 ? GetScene()->GetScripts().GetErrors().size() : 0;
    GetScene()->OnStop();
    GetWindow().SetCursorLocked(false);
    auto restored = MakeScene();
    SceneSerializer::Deserialize(*restored, m_Snapshot);
    SetScene(restored);
    m_Playing = false;
    m_EulerEntity = {};
    ApplyEditorGraphics();
    if (!GetScene()->GetEntity(m_Selected)) m_Selected = {};
    m_Status = scriptErrors ? Format("Stopped. {} script error(s) - see Output.", scriptErrors) : "Stopped - scene restored.";
    LAPIS_INFO("Editor: Stop");
}

// =============================================================================
// projects / scenes
// =============================================================================
Ref<Scene> EditorApp::MakeScene() {
    auto scene = CreateRef<Scene>(m_Project.Name.empty() ? "Untitled" : m_Project.Name);
    const std::string root = m_Project.Directory.empty() ? "." : m_Project.Directory;
    if (!m_Assets || m_Assets->GetRoot() != root) m_Assets = CreateRef<AssetManager>(root);
    scene->SetAssetRoot(root);
    scene->ShareAssets(m_Assets);
    return scene;
}

bool EditorApp::OpenProject(const std::string& dir) {
    if (dir.empty()) return false;
    auto project = Project::Load(dir);
    if (!project) { m_Status = "Could not open project: " + dir; return false; }
    if (m_Playing) StopPlay();
    m_Project = *project;
    if (m_Settings.PreviewGameGraphics) ApplyEditorGraphics();
    m_History.Clear();
    auto scene = MakeScene();
    m_ScenePath = m_Project.StartupScene;
    if (!SceneSerializer::Load(*scene, m_Project.Path(m_ScenePath)))
        m_Status = "Startup scene missing - created an empty scene";
    SetScene(scene);
    m_Dirty = false;
    m_Selected = {};
    m_EulerEntity = {};
    m_Collapsed.clear();
    ResetEditorCamera();
    const std::string abs = fs::absolute(dir).lexically_normal().string();
    m_Settings.LastProject = abs;
    m_Settings.AddRecent(abs);
    m_Settings.Save();
    GetWindow().SetTitle("Lapis Editor - " + m_Project.Name);
    m_Spec.Window.Title = "Lapis Editor - " + m_Project.Name;
    if (m_Status.empty() || m_Status.rfind("Could not", 0) == 0) m_Status = "Opened project '" + m_Project.Name + "'";
    LAPIS_INFO("Editor: opened project '{}' ({})", m_Project.Name, m_Project.Directory);
    return true;
}

bool EditorApp::OpenLevel(const std::string& relative) {
    if (m_Project.Directory.empty() || m_Playing) return false;
    auto scene = MakeScene();
    if (!SceneSerializer::Load(*scene, m_Project.Path(relative))) {
        m_Status = "Could not open level " + relative;
        return false;
    }
    m_History.Clear();
    SetScene(scene);
    m_ScenePath = relative;
    m_Selected = {};
    m_EulerEntity = {};
    m_Collapsed.clear();
    m_Dirty = false;
    m_Status = "Opened level " + relative;
    return true;
}

void EditorApp::NewUntitledScene() {
    m_Project = Project{};
    NewDefaultScene();
}

void EditorApp::NewDefaultScene() {
    auto scene = MakeScene();
    Entity cam = scene->CreateEntity("Camera");
    cam.Add<CameraComponent>();
    cam.Transform().Position = {0, 4, 12};
    cam.Transform().SetEulerDegrees({-15, 0, 0});
    Entity sun = scene->CreateEntity("Sun");
    sun.Transform().SetEulerDegrees({-50, 35, 0});
    auto& l = sun.Add<LightComponent>();
    l.Type = LightType::Directional;
    l.Intensity = 3.2f;
    Entity ground = scene->CreateEntity("Baseplate");
    ground.Transform().Position = {0, -0.5f, 0};
    ground.Transform().Scale = {64, 1, 64};
    auto& mr = ground.Add<MeshRendererComponent>();
    mr.MeshName = "Cube";
    mr.MeshAsset = scene->GetAssets().GetMesh("Cube");
    mr.MaterialAsset = Material::Create("Ground", {0.8f, 0.8f, 0.8f, 1}, 0.9f);
    mr.MaterialAsset->AlbedoMap = scene->GetAssets().GetTexture("Checker");
    mr.MaterialAsset->AlbedoMap->SetPath("Checker");
    mr.MaterialAsset->Tiling = {16, 16};
    ground.Add<ColliderComponent>();
    SetScene(scene);
    m_Selected = {};
    m_EulerEntity = {};
    ResetEditorCamera();
    m_Status = "New scene";
}

void EditorApp::SaveScene() {
    if (m_Project.Directory.empty()) {
        GetUI().OpenMessage("Save", "Create or open a project first (File > New Project or File > Open Project).");
        return;
    }
    if (m_ScenePath.empty()) m_ScenePath = m_Project.StartupScene;
    const std::string path = m_Project.Path(m_ScenePath);
    std::error_code ec;
    fs::create_directories(fs::path(path).parent_path(), ec);
    const bool ok = SceneSerializer::Save(*GetScene(), path);
    m_Status = ok ? "Saved " + m_ScenePath : "Save FAILED: " + path;
    if (ok) m_Dirty = false;
    LAPIS_INFO("{}", m_Status);
}

bool EditorApp::CreateProject(const std::string& templateName, const std::string& parentDir, const std::string& name) {
    const fs::path src = m_TemplatesRoot / templateName;
    if (!LapisApp::HasProject(src)) { GetUI().OpenMessage("New Project", "Template not found:\n" + src.string()); return false; }
    std::string safe = Packager::SafeName(name);
    std::error_code ec;
    fs::create_directories(parentDir, ec);
    fs::path dst = fs::path(parentDir) / safe;
    for (int i = 2; fs::exists(dst); ++i) dst = fs::path(parentDir) / (safe + "_" + std::to_string(i));
    fs::copy(src, dst, fs::copy_options::recursive, ec);
    if (ec) { GetUI().OpenMessage("New Project", "Could not create the project:\n" + ec.message()); return false; }
    if (auto p = Project::Load(dst.string())) {
        p->Name = name.empty() ? dst.filename().string() : name;
        p->Export = ExportSettings{};
        p->Save();
    }
    if (!OpenProject(dst.string())) return false;
    LAPIS_INFO("Created project '{}' from template {} in {}", name, templateName, dst.string());
    m_Status = "Created project '" + m_Project.Name + "' - press Play (F5) to try it";
    return true;
}

void EditorApp::OpenScript(const std::string& relative) {
    if (m_Code.Open(m_Project.Path(relative), fs::path(relative).filename().string())) { m_ShowCode = true; m_Code.SetFocus(true); }
}

void EditorApp::NewScript(bool python) {
    if (m_Project.Directory.empty()) { GetUI().OpenMessage("New Script", "Open or create a project first."); return; }
    const fs::path dir = fs::path(m_Project.Directory) / "Scripts";
    std::error_code ec;
    fs::create_directories(dir, ec);
    const std::string ext = python ? ".py" : ".luau";
    const std::string base = python ? "NewPythonScript" : "NewScript";
    fs::path file = dir / (base + ext);
    for (int i = 2; fs::exists(file); ++i) file = dir / (base + std::to_string(i) + ext);
    const std::string name = file.stem().string();
    if (python) {
        FileSystem::WriteText(file.string(),
            "# " + name + ".py - Python script (Luau is the main scripting language; Python needs Python 3.8+ installed)\n"
            "# Attach it to an entity in Properties. Docs: Docs/Scripting.md (Python section).\n"
            "from lapis import *\n\n\n"
            "class " + name + "(Script):\n"
            "    speed = 90.0\n\n"
            "    def on_start(self):\n"
            "        print(\"Hello from\", self.entity.name)\n\n"
            "    def on_update(self, dt):\n"
            "        r = self.entity.rotation\n"
            "        self.entity.rotation = Vector3(r.x, r.y + self.speed * dt, r.z)\n");
        if (!Python::Initialize()) GetUI().OpenMessage("Python", Python::Status());
    } else {
        FileSystem::WriteText(file.string(),
            "-- " + name + ".luau\n"
            "-- Attach this script to an entity (Properties) or spawn with Script = \"Scripts/" + file.filename().string() + "\".\n"
            "local " + name + " = {}\n\n"
            "function " + name + ":OnStart()\n    print(\"Hello from \" .. self.Entity.Name)\nend\n\n"
            "function " + name + ":OnUpdate(dt: number)\nend\n\n"
            "return " + name + "\n");
    }
    OpenScript("Scripts/" + file.filename().string());
    if (Entity e = GetScene()->GetEntity(m_Selected); e && !e.Has<LuauScriptComponent>()) {
        RecordUndo();
        e.Add<LuauScriptComponent>().ScriptPath = "Scripts/" + file.filename().string();
    }
}

std::vector<std::string> EditorApp::ProjectFiles(const std::string& folder, const std::vector<std::string>& extensions) const {
    std::vector<std::string> out;
    if (m_Project.Directory.empty()) return out;
    const fs::path root = fs::path(m_Project.Directory);
    std::error_code ec;
    if (!fs::is_directory(root / folder, ec)) return out;
    for (auto it = fs::recursive_directory_iterator(root / folder, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) break;
        if (!it->is_regular_file(ec)) continue;
        std::string ext = it->path().extension().string();
        for (char& c : ext) c = (char)std::tolower((unsigned char)c);
        if (std::find(extensions.begin(), extensions.end(), ext) == extensions.end()) continue;
        out.push_back(fs::relative(it->path(), root, ec).generic_string());
    }
    std::sort(out.begin(), out.end());
    return out;
}

void EditorApp::ImportModel() {
    if (m_Project.Directory.empty()) { GetUI().OpenMessage("Import", "Open or create a project first."); return; }
    const std::string file = LapisApp::OpenFileDialog("Import 3D model", "3D models", {"*.obj", "*.glb", "*.gltf"});
    if (file.empty()) {
        m_Status = "Import: put .obj / .glb files into the project's Models folder (they appear in the Toolbox)";
        LapisApp::OpenInShell((fs::path(m_Project.Directory) / "Models").string());
        return;
    }
    const fs::path src(file);
    const fs::path dstDir = fs::path(m_Project.Directory) / "Models";
    std::error_code ec;
    fs::create_directories(dstDir, ec);
    const fs::path dst = dstDir / src.filename();
    if (fs::absolute(src, ec) != fs::absolute(dst, ec)) fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
    if (ec) { GetUI().OpenMessage("Import", "Could not copy the model:\n" + ec.message()); return; }
    // A .gltf references buffers and textures by relative path: copy each,
    // keeping sub-folders (textures/albedo.png stays next to the model).
    int missing = 0;
    if (src.extension() == ".gltf") {
        for (const std::string& rel : GltfLoader::ExternalFiles(src.string())) {
            const fs::path from = (src.parent_path() / rel).lexically_normal(), to = (dstDir / rel).lexically_normal();
            std::error_code fe;
            fs::create_directories(to.parent_path(), fe);
            if (fs::absolute(from, fe) != fs::absolute(to, fe)) fs::copy_file(from, to, fs::copy_options::overwrite_existing, fe);
            if (fe) ++missing;
        }
    }
    const std::string rel = "Models/" + dst.filename().string();
    GetScene()->GetAssets().Evict(rel);   // re-importing a file with the same name must reload it
    Entity e = SpawnPrimitive(rel, false, dst.stem().string());
    if (e && !e.Get<MeshRendererComponent>().MeshAsset) m_Status = "Imported " + rel + " (could not load it - see Output)";
    else if (missing) m_Status = "Imported " + rel + " (" + std::to_string(missing) + " referenced file(s) missing - see Output)";
    else m_Status = "Imported " + rel;
}

// =============================================================================
// editing
// =============================================================================
Vec3 EditorApp::SpawnPoint() const {
    const Quat rot = Quat::FromEuler({Radians(m_Pitch), Radians(m_Yaw), 0});
    Vec3 p = m_CamPos + (rot * Vec3::Forward()) * 8.0f;
    p.y = std::max(p.y, 0.5f);
    if (m_Settings.Snap) for (int i = 0; i < 3; ++i) p[i] = std::round(p[i] / m_Settings.MoveSnap) * m_Settings.MoveSnap;
    return p;
}

Entity EditorApp::SpawnPrimitive(const std::string& mesh, bool physics, const std::string& name) {
    if (m_Playing) return {};
    RecordUndo();
    Scene& s = *GetScene();
    std::string n = name;
    if (n.empty()) n = physics ? (mesh == "Cube" ? "Crate" : "Ball") : mesh == "Cube" ? "Part" : mesh;
    Entity e = s.CreateEntity(n);
    e.Transform().Position = SpawnPoint();
    auto& mr = e.Add<MeshRendererComponent>();
    mr.MeshName = mesh;
    mr.MeshAsset = s.GetAssets().GetMesh(mesh);
    mr.MaterialAsset = Material::Create(n, {1, 1, 1, 1}, 0.5f);
    if (physics) {
        mr.Tint = mesh == "Cube" ? Vec4(0.78f, 0.58f, 0.36f, 1.0f) : Vec4(0.95f, 0.55f, 0.2f, 1.0f);
        e.Add<ColliderComponent>().Shape = mesh == "Sphere" ? ColliderShape::Sphere : ColliderShape::Box;
        e.Add<RigidBodyComponent>();
    } else if (mesh == "Cube" || mesh == "Sphere" || mesh == "Plane") {
        mr.Tint = {0.64f, 0.66f, 0.7f, 1.0f};
    }
    if (mesh == "Cube" && !physics) e.Transform().Scale = {4, 1, 2};
    Select(e.GetID());
    return e;
}

Entity EditorApp::SpawnLight(bool directional) {
    if (m_Playing) return {};
    RecordUndo();
    Entity e = GetScene()->CreateEntity(directional ? "Sun" : "Point Light");
    auto& l = e.Add<LightComponent>();
    if (directional) {
        l.Type = LightType::Directional;
        l.Intensity = 3.0f;
        e.Transform().SetEulerDegrees({-50, 35, 0});
        e.Transform().Position = SpawnPoint() + Vec3(0, 4, 0);
    } else {
        e.Transform().Position = SpawnPoint() + Vec3(0, 1.5f, 0);
    }
    Select(e.GetID());
    return e;
}

Entity EditorApp::SpawnCamera() {
    if (m_Playing) return {};
    RecordUndo();
    Entity e = GetScene()->CreateEntity("Camera");
    auto& c = e.Add<CameraComponent>();
    c.Primary = !GetScene()->GetPrimaryCameraEntity();
    e.Transform().Position = m_CamPos;
    e.Transform().SetEulerDegrees({m_Pitch, m_Yaw, 0});
    Select(e.GetID());
    return e;
}

Entity EditorApp::SpawnEmpty(const std::string& name) {
    if (m_Playing) return {};
    RecordUndo();
    Entity e = GetScene()->CreateEntity(name);
    e.Transform().Position = SpawnPoint();
    Select(e.GetID());
    return e;
}

void EditorApp::DuplicateSelected() {
    if (m_Playing) return;
    Scene& s = *GetScene();
    Entity src = s.GetEntity(m_Selected);
    if (!src) return;
    RecordUndo();
    // Copy component values first: adding to a pool may move its storage.
    TransformComponent t = src.Get<TransformComponent>();
    std::optional<MeshRendererComponent> mr;
    std::optional<ColliderComponent> col;
    std::optional<RigidBodyComponent> rb;
    std::optional<LightComponent> light;
    std::optional<CameraComponent> cam;
    std::optional<std::string> script;
    if (auto* c = src.TryGet<MeshRendererComponent>()) mr = *c;
    if (auto* c = src.TryGet<ColliderComponent>()) col = *c;
    if (auto* c = src.TryGet<RigidBodyComponent>()) rb = *c;
    if (auto* c = src.TryGet<LightComponent>()) light = *c;
    if (auto* c = src.TryGet<CameraComponent>()) cam = *c;
    if (auto* c = src.TryGet<LuauScriptComponent>()) script = c->ScriptPath;

    Entity copy = s.CreateEntity(src.GetName());
    const float step = m_Settings.Snap ? std::max(m_Settings.MoveSnap, 1.0f) : 1.5f;
    t.Position += Vec3(step, 0, 0);
    t.PrevPosition = t.Position;
    copy.Get<TransformComponent>() = t;
    if (mr) {
        if (mr->MaterialAsset) mr->MaterialAsset = CreateRef<Material>(*mr->MaterialAsset);
        copy.Add<MeshRendererComponent>(*mr);
    }
    if (col) copy.Add<ColliderComponent>(*col);
    if (rb) copy.Add<RigidBodyComponent>(*rb);
    if (light) copy.Add<LightComponent>(*light);
    if (cam) { cam->Primary = false; copy.Add<CameraComponent>(*cam); }
    if (script) copy.Add<LuauScriptComponent>().ScriptPath = *script;
    Select(copy.GetID());
}

void EditorApp::DeleteSelected() {
    if (m_Playing) return;
    Entity e = GetScene()->GetEntity(m_Selected);
    if (!e) return;
    RecordUndo();
    GetScene()->DestroyEntity(e);
    GetScene()->FlushPendingDestroys();   // edit mode has no update loop to do it
    m_Selected = {};
}

void EditorApp::GroupSelected() {
    if (m_Playing) return;
    Entity e = GetScene()->GetEntity(m_Selected);
    if (!e) return;
    RecordUndo();
    Scene& s = *GetScene();
    s.UpdateTransforms();
    Entity group = s.CreateEntity("Group");
    group.Transform().Position = e.Transform().WorldPosition();
    if (Entity parent = s.GetEntity(e.Transform().Parent)) {
        group.Transform().Position = Inverse(parent.Transform().World).TransformPoint(group.Transform().Position);
        s.SetParent(group, parent);
    }
    group.Transform().PrevPosition = group.Transform().Position;
    s.UpdateTransforms();
    Reparent(e, group);
    Select(group.GetID());
}

// Keeps the child's world position when it moves to a new parent.
void EditorApp::Reparent(Entity child, Entity parent) {
    Scene& s = *GetScene();
    if (!child || (parent && child.GetID() == parent.GetID())) return;
    s.UpdateTransforms();
    const Vec3 world = child.Transform().WorldPosition();
    const EntityID before = child.Transform().Parent;
    s.SetParent(child, parent);
    if (child.Transform().Parent == before && parent) return;   // refused (cycle)
    auto& t = child.Transform();
    t.Position = parent ? Inverse(parent.Transform().World).TransformPoint(world) : world;
    t.PrevPosition = t.Position;
    if (parent) m_Collapsed.erase(parent.GetID().Index);
}

} // namespace LapisEditor

// =============================================================================
// entry point
// =============================================================================
Lapis::Application* Lapis::CreateApplication(int argc, char** argv) {
    using namespace LapisEditor;
    LapisApp::Args args(argc, argv);
    if (args.Has("--console")) LapisApp::AttachConsole();
    if (args.Has("--headless")) LapisApp::SetEnv("LAPIS_HEADLESS", "1");

    EditorSettings settings;
    settings.Load();
    std::string project = args.Value("--project");
    if (project.empty() && LapisApp::HasProject(settings.LastProject)) project = settings.LastProject;
    if (project.empty()) project = LapisApp::FindProject("");

    ApplicationSpec spec;
    spec.Window.Title = "Lapis Editor";
    spec.Window.Width = std::max(1u, ParseNumberOr<u32>(args.Value("--width"), 1600));
    spec.Window.Height = std::max(1u, ParseNumberOr<u32>(args.Value("--height"), 900));
    spec.Window.VSync = settings.Viewport.VSync;
    spec.GraphicsAPI = RHI::ResolveAPIChoice(args.Value("--api", settings.GraphicsAPI));
    spec.MSAASamples = settings.Viewport.MSAASamples();
    spec.LogFile = (fs::path(LapisApp::ExeDir()) / "Logs" / "LapisEditor.log").string();
    spec.MaxFrames = ParseNumberOr<u64>(args.Value("--frames"), 0);
    spec.ScreenshotOnExit = args.Value("--screenshot");
    spec.ShowStatsInTitle = false;
    spec.AutoStartScene = false;
    return new EditorApp(spec, settings, project);
}
