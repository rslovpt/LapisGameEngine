#pragma once
// Lapis Editor - Roblox Studio / Unreal style editor shell.
//
//   Top:     FILE menu + ribbon tabs (Home / Model / Test / View) with icon tools
//   Left:    Toolbox (insert parts, lights, cameras, project models)
//   Center:  viewport (scene or code editor tabs)
//   Right:   Explorer (scene tree) over Properties (editable component grid)
//   Bottom:  Output (log) + command bar (runs Luau)
//   Panels are resizable with splitters; the layout is saved in LapisEditor.ini.
//
// Files: Main.cpp (lifecycle, camera, gizmo, play mode, projects, editing),
//        EditorLayout.cpp (ribbon, docking, viewport), EditorPanels.cpp
//        (Explorer, Properties, Toolbox, Output), EditorDialogs.cpp (settings,
//        export, new project).

#include <atomic>
#include <deque>
#include <filesystem>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "../Common/AppUtils.h"

#include "Lapis/Lapis.h"
#include "Lapis/Runtime/Packager.h"
#include "Lapis/UI/CodeEditor.h"

namespace fs = std::filesystem;

namespace LapisEditor {

using namespace Lapis;

// --- persistent editor settings (LapisEditor.ini next to the exe) -------------
struct EditorSettings {
    std::string LastProject;
    std::vector<std::string> RecentProjects;      // most recent first
    GraphicsSettings Viewport = DefaultViewport(); // editor viewport quality (never exported)
    bool PreviewGameGraphics = false;
    std::string GraphicsAPI = "Auto";
    bool PerfPromptShown = false;
    bool ShowStats = true;
    bool ShowExplorer = true, ShowProperties = true, ShowToolbox = true, ShowOutput = true;
    float CameraSpeed = 8.0f;
    float UIScale = 1.0f;
    // Layout (UI units)
    float LeftWidth = 230.0f, RightWidth = 330.0f, BottomHeight = 180.0f, RightSplit = 0.42f;
    // Snapping
    bool  Snap = false;
    float MoveSnap = 0.5f, RotateSnap = 15.0f;

    static fs::path File();
    void Load();
    void Save() const;
    void AddRecent(const std::string& dir);
    static GraphicsSettings DefaultViewport();
};

fs::path FindRepoFolder(const char* name);

struct LogLine {
    LogLevel Level;
    std::string Text;
};

// Undo / redo snapshots (serialized scenes) with a memory budget: the oldest
// undo steps are dropped once the history holds more than MaxSteps snapshots
// or MaxBytes of text.
class UndoHistory {
public:
    static constexpr size_t MaxSteps = 100;
    static constexpr size_t MaxBytes = size_t(64) << 20;   // 64 MB

    void Record(std::string snapshot);                    // new edit: clears redo
    bool CanUndo() const { return !m_Undo.empty(); }
    bool CanRedo() const { return !m_Redo.empty(); }
    // Moves `current` to the other stack and returns the snapshot to restore.
    std::string Undo(std::string current);
    std::string Redo(std::string current);
    void Clear() { m_Undo.clear(); m_Redo.clear(); m_Bytes = 0; }
    size_t Bytes() const { return m_Bytes; }

private:
    void Trim();
    std::deque<std::string> m_Undo, m_Redo;
    size_t m_Bytes = 0;
};

enum class GizmoMode { Select, Move, Scale, Rotate };
enum class RibbonTab { Home, Model, Test, View };

class EditorApp : public Application {
public:
    EditorApp(const ApplicationSpec& spec, EditorSettings settings, std::string projectDir);

protected:
    bool OnInit() override;
    void OnShutdown() override;
    void OnScriptQuit() override { if (m_Playing) StopPlay(); }
    float GetUIScale() override { return GetWindow().GetContentScale() * m_Settings.UIScale; }
    Vec4 GetGameViewport() override { return m_Viewport; }
    Vec4 GetSceneViewport() override { return m_Viewport; }
    const CameraView* GetCameraOverride() override;
    void OnUpdate(float dt) override;
    void OnRender() override;
    void OnUI(UIContext& ui) override;
    void OnScriptGraphics(const GraphicsSettings& settings) override;

private:
    // ---- layout (EditorLayout.cpp) ----
    void ComputeLayout(float w, float h);
    void DrawTopBar(UIContext& ui);
    void DrawRibbon(UIContext& ui);
    void DrawFileMenu(UIContext& ui);
    void DrawViewportChrome(UIContext& ui);
    void DrawStatusBar(UIContext& ui);
    float RibbonGroup(UIContext& ui, float x, const std::string& name, float width);

    // ---- panels (EditorPanels.cpp) ----
    void DrawExplorer(UIContext& ui, float x, float y, float w, float h);
    void DrawProperties(UIContext& ui, float x, float y, float w, float h);
    void DrawToolbox(UIContext& ui, float x, float y, float w, float h);
    void RunToolAction(int action);
    void DrawOutput(UIContext& ui, float x, float y, float w, float h);
    void DrawEntityContextMenu(UIContext& ui);
    void DrawAddComponentMenu(UIContext& ui);
    void DrawEnvironmentProperties(UIContext& ui, float x, float& y, float w);
    Icon EntityIcon(Entity e) const;
    std::string EntityType(Entity e) const;
    void RunCommand(const std::string& command);
    void DrawColorPalette(UIContext& ui);
    void RefreshProjectFiles(bool force = false);
    const std::vector<std::string>& OptionsWith(const std::vector<std::string>& options, const std::string& current, int& index);

    // ---- dialogs (EditorDialogs.cpp) ----
    void DrawSettingsDialog(UIContext& ui);
    void DrawViewportQualityDialog(UIContext& ui);
    void DrawGameGraphicsDialog(UIContext& ui);
    void DrawExportDialog(UIContext& ui);
    void DrawNewProjectDialog(UIContext& ui);
    struct GraphicsPanelState { int Tab = 0; float Scroll = 0.0f; };
    bool DrawGraphicsFields(UIContext& ui, GraphicsSettings& gs, GraphicsPanelState& state, float bottom, bool game);
    void OpenExportDialog();
    void StartExport();
    void UpdateExport(UIContext& ui);

    // ---- camera, gizmo, picking (Main.cpp) ----
    void UpdateEditorCamera(float dt);
    bool MouseInViewport() const;
    bool ToScreen(const Vec3& p, Vec2& out) const;     // window pixels
    Ray  MouseRay() const;
    float GizmoSize(const Vec3& at) const;
    int  HoveredAxis(const Vec3& origin, float size) const;
    void UpdateGizmo();
    void DrawGizmo(Renderer& r, Entity e);
    void PickAtMouse();
    void FocusSelected();
    void ResetEditorCamera();
    void CheckPerformance(float dt);
    void ApplyEditorGraphics();

    // ---- play / undo ----
    void RecordUndo();
    void RestoreSnapshot(const std::string& text);
    void Undo();
    void Redo();
    void TogglePlay() { if (m_Playing) StopPlay(); else StartPlay(); }
    void StartPlay();
    void StopPlay();

    // ---- projects / scenes ----
    Ref<Scene> MakeScene();
    bool OpenProject(const std::string& dir);
    void NewUntitledScene();
    void NewDefaultScene();
    void SaveScene();
    bool CreateProject(const std::string& templateName, const std::string& parentDir, const std::string& name);
    void OpenScript(const std::string& relative);
    void NewScript(bool python = false);
    void ImportModel();
    std::vector<std::string> ProjectFiles(const std::string& folder, const std::vector<std::string>& extensions) const;
    void ShowControls();

    // ---- editing ----
    Vec3 SpawnPoint() const;
    Entity SpawnPrimitive(const std::string& mesh, bool physics, const std::string& name = "");
    Entity SpawnLight(bool directional);
    Entity SpawnCamera();
    Entity SpawnEmpty(const std::string& name = "Folder");
    void DuplicateSelected();
    void DeleteSelected();
    void GroupSelected();
    void Reparent(Entity child, Entity parent);
    void Select(EntityID id) { m_Selected = id; m_LightingSelected = false; }

    // ---- state ----
    struct ExportJob {
        std::thread Thread;
        std::atomic<bool> Running{false}, Done{false};
        std::atomic<float> Progress{0.0f};
        std::mutex Mutex;
        std::string Step;
        Packager::Result Result;
        Project Snapshot;
    } m_Export;

    EditorSettings m_Settings;
    std::string m_StartProject;
    Project m_Project;
    fs::path m_ProjectsRoot, m_TemplatesRoot, m_ExportRoot;

    // Layout rectangles (UI units): x, y, w, h
    Vec4 m_Viewport{0, 0, 1, 1}, m_LeftDock, m_RightDock, m_BottomDock;
    RibbonTab m_Tab = RibbonTab::Home;
    bool m_ShowCode = false;      // center shows the code editor instead of the scene

    // Dialogs
    bool m_ShowSettings = false, m_ShowGraphics = false, m_ShowViewportQuality = false;
    bool m_ShowExport = false, m_ShowNewProject = false;
    GraphicsPanelState m_GamePanel, m_ViewportPanel;
    std::string m_NewProjectName = "MyGame", m_NewProjectDir;
    int m_NewProjectTemplate = 0;

    // Explorer / Properties / Toolbox / Output
    std::string m_ExplorerFilter, m_ToolboxFilter, m_Command;
    std::vector<std::string> m_CommandHistory;
    float m_ExplorerScroll = 0, m_PropertiesScroll = 0, m_ToolboxScroll = 0, m_OutputScroll = 0;
    bool  m_OutputFollow = true, m_OutputErrorsOnly = false;
    std::set<u32> m_Collapsed;                   // collapsed explorer nodes (entity index)
    struct ExplorerRow {
        enum Type : u8 { Object, Workspace, Lighting };
        EntityID Id;
        u16  Depth;
        bool HasChildren;
        Type Kind;
    };
    // Explorer scratch (rebuilt every frame, capacity kept).
    std::vector<ExplorerRow> m_ExplorerRows;
    std::vector<u32>         m_TreeFirst, m_TreeCursor;
    std::vector<EntityID>    m_TreeChildren, m_TreeRoots;
    std::vector<std::pair<EntityID, int>> m_TreeStack;
    EntityID m_ExplorerLastSelected;
    std::set<std::string> m_ClosedCategories;    // collapsed property categories
    EntityID m_RenameEntity;
    std::string m_RenameText;
    EntityID m_DragEntity;
    Vec2 m_DragStart;
    bool m_Dragging = false;
    EntityID m_ContextEntity;
    bool m_LightingSelected = false;
    EntityID m_EulerEntity;
    Vec3 m_EulerCache{0.0f};
    int  m_PaletteTarget = 0;                   // 1 = mesh tint, 2 = light color
    EntityID m_PaletteEntity;
    Vec2 m_PaletteAnchor;
    std::vector<std::string> m_ModelFiles, m_TextureFiles, m_SceneFiles, m_ScriptFiles;
    std::vector<std::string> m_MeshOptions, m_TextureOptions;   // combo lists (cached per scan)
    std::vector<std::string> m_ComboScratch;
    std::vector<std::string> m_ModelNames;      // file stems of m_ModelFiles (cached per scan)
    std::vector<Icon>        m_ModelIcons;
    std::vector<u32>         m_ToolboxShown;    // scratch: filtered toolbox items
    double m_FileScanTime = -100.0;
    std::deque<LogLine> m_Log;
    std::vector<u32>     m_OutputIndex;        // scratch: filtered line indices
    std::vector<LogLine> m_OutputVisible;      // scratch: lines on screen
    size_t m_OutputVisibleCount = 0;
    int    m_OutputFirst = 0;
    std::mutex m_LogMutex;
    int  m_LogListener = -1;
    size_t m_LogWarnings = 0, m_LogErrors = 0;

    bool m_Playing = false;
    float m_PerfTime = 0.0f;
    u32   m_PerfFrames = 0;
    CodeEditor m_Code;
    std::string m_Snapshot;
    UndoHistory m_History;
    Ref<AssetManager> m_Assets;         // one asset cache per project, shared by every scene snapshot
    std::string m_Status;
    EntityID m_Selected;

    CameraView m_EditorView;
    GizmoMode m_GizmoMode = GizmoMode::Move;
    int  m_GizmoAxis = -1, m_GizmoHover = -1;
    Vec2 m_GizmoLastMouse;
    float m_GizmoAccum = 0.0f;      // unsnapped drag amount (for snapping)
    float m_GizmoStartValue = 0.0f;
    Vec3 m_CamPos{0, 5, 14};
    float m_Yaw = 0, m_Pitch = -15;
    bool m_Flying = false;

    static constexpr float TopBarHeight = 30.0f;
    static constexpr float RibbonHeight = 86.0f;
    static constexpr float StatusHeight = 22.0f;
    static constexpr float TabStripHeight = 28.0f;
    static constexpr float SplitterSize = 5.0f;
};

} // namespace LapisEditor
