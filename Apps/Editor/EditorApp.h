#pragma once
// Lapis Editor - editor shell laid out like Unreal Engine 5's level editor.
//
//   Top:     menu bar (File / Edit / Window / Tools / Help), document tabs
//            (level / scripts), main toolbar (save, content, selection mode,
//            quick add, play controls, platforms, settings)
//   Left:    Place Actors (categories + actors to add, project models)
//   Center:  viewport with its toolbar (tools, snapping, camera, view, show)
//   Right:   Outliner (scene tree with columns) over Details (properties)
//   Bottom:  Content Browser / Output Log tabs; bottom bar with the content
//            drawer, output log, console command and save state
//   Panels are resizable with splitters; the layout is saved in LapisEditor.ini.
//
// Files: Main.cpp (lifecycle, camera, gizmo, play mode, projects, editing),
//        EditorLayout.cpp (menus, toolbars, docking, viewport, bottom bar),
//        EditorPanels.cpp (Outliner, Details, Place Actors, Content Browser,
//        Output Log), EditorDialogs.cpp (settings, export, new project).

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
    bool ShowExplorer = true, ShowProperties = true, ShowToolbox = true, ShowOutput = true;   // Outliner, Details, Place Actors, bottom panel
    int  BottomTab = 0;                       // 0 = Content Browser, 1 = Output Log
    float CameraSpeed = 8.0f;
    float UIScale = 1.0f;
    // Layout (UI units)
    float LeftWidth = 270.0f, RightWidth = 340.0f, BottomHeight = 220.0f, RightSplit = 0.42f;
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
// Actors that Place Actors / Quick Add create.
enum class ToolAction : u8 { Part, Sphere, Plane, Crate, Ball, Empty, PointLight, Sun, Camera, SpawnPoint, Trigger, Script, Count };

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
    void DrawMenuBar(UIContext& ui);
    void DrawFileMenuItems(UIContext& ui);
    void DrawDocumentTabs(UIContext& ui);
    void DrawMainToolbar(UIContext& ui);
    void DrawToolbarPopups(UIContext& ui);
    void DrawViewportToolbar(UIContext& ui);
    void DrawViewportChrome(UIContext& ui);
    void DrawStatusBar(UIContext& ui);
    void DrawNotification(UIContext& ui);
    // Toolbar button: icon, optional label and drop-down caret. Advances x.
    bool ToolbarButton(UIContext& ui, float& x, float y, float h, Icon icon, const char* label, bool dropdown,
                       const std::string& tooltip, bool enabled = true, bool active = false, bool darkBackground = false);

    // ---- panels (EditorPanels.cpp) ----
    void DrawExplorer(UIContext& ui, float x, float y, float w, float h);     // Outliner
    void DrawProperties(UIContext& ui, float x, float y, float w, float h);   // Details
    void DrawToolbox(UIContext& ui, float x, float y, float w, float h);      // Place Actors
    void RunToolAction(ToolAction action);
    void DrawPanelPopups(UIContext& ui);     // panel menus, drawn on top of everything
    void DrawBottomPanel(UIContext& ui, float x, float y, float w, float h);
    void DrawContentBrowser(UIContext& ui, float x, float y, float w, float h);
    void DrawOutput(UIContext& ui, float x, float y, float w, float h);       // Output Log
    void DrawQuickAddItems(UIContext& ui);
    void ActivateContentItem(size_t index);
    void DrawEntityContextMenu(UIContext& ui);
    void DrawAddComponentMenu(UIContext& ui);
    void DrawEnvironmentProperties(UIContext& ui, float x, float& y, float w);
    Icon EntityIcon(Entity e) const;
    const char* EntityType(Entity e) const;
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
    bool OpenLevel(const std::string& relative);   // another scene of the project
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
    bool m_ShowCode = false;      // center shows the code editor instead of the scene
    bool m_Dirty = false;         // unsaved changes in the level
    std::string m_ScenePath;      // the open level, relative to the project (Save writes it)
    std::string m_StatusShown;    // notification toast (Unreal-style, bottom right)
    double m_StatusTime = -100.0;

    // Dialogs
    bool m_ShowSettings = false, m_ShowGraphics = false, m_ShowViewportQuality = false;
    bool m_ShowExport = false, m_ShowNewProject = false;
    GraphicsPanelState m_GamePanel, m_ViewportPanel;
    std::string m_NewProjectName = "MyGame", m_NewProjectDir;
    int m_NewProjectTemplate = 0;

    // Outliner / Details / Place Actors / Content Browser / Output Log
    std::string m_ExplorerFilter, m_ToolboxFilter, m_Command, m_DetailsFilter, m_OutputFilter, m_ContentFilter;
    int  m_PlaceCategory = 1;                    // Place Actors: selected category
    std::vector<u8> m_RecentActions;             // Place Actors: recently placed (newest first)
    std::string m_ContentFolder;                 // Content Browser: current folder ("" = all)
    struct ContentItem { std::string Path, Name; Icon Ic; Vec4 TypeColor; const char* Type; };
    std::vector<ContentItem> m_ContentItems;     // cached per file scan
    std::vector<std::string> m_ContentFolders;
    std::vector<u32> m_ContentShown;             // scratch: filtered items
    int  m_ContentSelected = -1;
    float m_ContentScroll = 0.0f;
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
    std::vector<std::string> m_MeshOptions, m_TextureOptions, m_NormalMapOptions;   // combo lists (cached per scan)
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

    static constexpr float MenuBarHeight = 30.0f;
    static constexpr float DocTabHeight = 28.0f;
    static constexpr float ToolbarHeight = 42.0f;
    static constexpr float PanelGap = 3.0f;          // window background between panels (splitters live here)
    static constexpr float StatusHeight = 28.0f;
    static constexpr float ViewportToolbarHeight = 34.0f;
};

} // namespace LapisEditor
