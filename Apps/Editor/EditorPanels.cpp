// Lapis Editor - docked panels in the style of Unreal Engine 5: Outliner
// (scene tree with columns), Details (component properties), Place Actors
// (categories + actors), Content Browser (project files as tiles) and the
// Output Log, plus their context menus and the color palette.

#include "EditorApp.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <iterator>

#include "Lapis/Scripting/Python/PythonScripting.h"

namespace LapisEditor {

namespace {
    constexpr float RowH = 22.0f;           // Outliner rows
    constexpr float DetailRowH = 26.0f;     // Details rows
    constexpr float DockHeader = UIContext::DockHeaderHeight;

    // Case-insensitive substring test without allocating.
    bool ContainsNoCase(std::string_view text, std::string_view needle) {
        if (needle.empty()) return true;
        const auto it = std::search(text.begin(), text.end(), needle.begin(), needle.end(), [](char a, char b) {
            return std::tolower((unsigned char)a) == std::tolower((unsigned char)b);
        });
        return it != text.end();
    }

    // Longest prefix of `text` that fits in `maxWidth` ("..." appended by the caller when cut).
    std::string_view FitText(UIRenderer& r, std::string_view text, float scale, float maxWidth, bool& cut, int font = Font::UI) {
        cut = false;
        if (r.TextWidth(text, scale, font) <= maxWidth) return text;
        cut = true;
        const float dots = r.TextWidth("...", scale, font);
        size_t n = text.size();
        while (n > 1 && r.TextWidth(text.substr(0, n), scale, font) + dots > maxWidth) --n;
        return text.substr(0, n);
    }

    // Text clipped to a width with "..." when it doesn't fit.
    void TextFit(UIRenderer& r, float x, float y, std::string_view text, const Vec4& color, float maxWidth, float scale = 1.0f, int font = Font::UI) {
        bool cut = false;
        const std::string_view shown = FitText(r, text, scale, maxWidth, cut, font);
        const float end = r.Text(x, y, shown, color, scale, font);
        if (cut) r.Text(end, y, "...", color, scale, font);
    }

    // Roblox-style quick colors (sRGB 0..1).
    const Vec3 kPalette[] = {
        {0.95f, 0.95f, 0.95f}, {0.78f, 0.78f, 0.8f}, {0.64f, 0.66f, 0.7f}, {0.39f, 0.4f, 0.43f}, {0.2f, 0.2f, 0.22f}, {0.07f, 0.07f, 0.08f},
        {0.77f, 0.16f, 0.11f}, {1.0f, 0.35f, 0.35f}, {0.85f, 0.52f, 0.25f}, {1.0f, 0.69f, 0.0f}, {0.96f, 0.8f, 0.19f}, {1.0f, 0.95f, 0.6f},
        {0.29f, 0.59f, 0.29f}, {0.16f, 0.5f, 0.28f}, {0.64f, 0.85f, 0.38f}, {0.14f, 0.65f, 0.6f}, {0.35f, 0.83f, 0.85f}, {0.59f, 0.78f, 0.93f},
        {0.05f, 0.41f, 0.67f}, {0.13f, 0.33f, 0.86f}, {0.2f, 0.18f, 0.55f}, {0.42f, 0.2f, 0.62f}, {0.71f, 0.5f, 0.86f}, {1.0f, 0.6f, 0.8f},
        {0.49f, 0.36f, 0.27f}, {0.63f, 0.37f, 0.21f}, {0.8f, 0.56f, 0.41f}, {0.84f, 0.77f, 0.6f}, {0.5f, 0.56f, 0.4f}, {0.34f, 0.42f, 0.25f},
    };

    // ---- Place Actors -------------------------------------------------------
    struct ToolItem { Icon Ic; const char* Label; ToolAction Action; };
    constexpr ToolItem kTools[] = {
        {Icon::EmptyActor, "Empty Actor", ToolAction::Empty},     {Icon::Cube, "Cube", ToolAction::Part},
        {Icon::SphereMono, "Sphere", ToolAction::Sphere},         {Icon::PlaneMono, "Plane", ToolAction::Plane},
        {Icon::BulbMono, "Point Light", ToolAction::PointLight},  {Icon::SunMono, "Directional Light", ToolAction::Sun},
        {Icon::CameraMono, "Camera", ToolAction::Camera},         {Icon::PhysicsBall, "Physics Ball", ToolAction::Ball},
        {Icon::Cube, "Physics Crate", ToolAction::Crate},         {Icon::SpawnMono, "Spawn Point", ToolAction::SpawnPoint},
        {Icon::TriggerBox, "Trigger Volume", ToolAction::Trigger}, {Icon::ScriptMono, "Script Actor", ToolAction::Script},
    };
    const ToolItem& Tool(ToolAction a) {
        for (const ToolItem& t : kTools) if (t.Action == a) return t;
        return kTools[0];
    }
    struct PlaceCategory { Icon Ic; const char* Name; };
    constexpr PlaceCategory kCategories[] = {
        {Icon::Clock, "Recent"}, {Icon::Cube, "Basic"}, {Icon::BulbMono, "Lights"}, {Icon::Shapes, "Shapes"},
        {Icon::PhysicsBall, "Physics"}, {Icon::Flag, "Gameplay"}, {Icon::MeshMono, "Models"}, {Icon::OutlinerList, "All"},
    };
    bool InCategory(ToolAction a, int category) {
        switch (category) {
            case 1: return a == ToolAction::Empty || a == ToolAction::Part || a == ToolAction::Sphere || a == ToolAction::Plane ||
                           a == ToolAction::PointLight || a == ToolAction::Camera || a == ToolAction::SpawnPoint || a == ToolAction::Trigger;
            case 2: return a == ToolAction::PointLight || a == ToolAction::Sun;
            case 3: return a == ToolAction::Part || a == ToolAction::Sphere || a == ToolAction::Plane;
            case 4: return a == ToolAction::Crate || a == ToolAction::Ball;
            case 5: return a == ToolAction::SpawnPoint || a == ToolAction::Trigger || a == ToolAction::Script || a == ToolAction::Camera;
            case 7: return true;
            default: return false;
        }
    }

    // ---- Content Browser ------------------------------------------------------
    // Asset type colors, as in Unreal's content browser.
    const Vec4 kLevelColor = ColorHex(0xF09A2A), kScriptColor = ColorHex(0x3A7BD5), kPythonColor = ColorHex(0xE8C547),
               kMeshColor = ColorHex(0x21C6C6), kTextureColor = ColorHex(0xC04848);
}

// =============================================================================
// entity icons / types (Outliner, Details)
// =============================================================================
Icon EditorApp::EntityIcon(Entity e) const {
    if (e.Has<CameraComponent>()) return Icon::CameraMono;
    if (auto* l = e.TryGet<LightComponent>()) return l->Type == LightType::Directional ? Icon::SunMono : Icon::BulbMono;
    if (auto* sc = e.TryGet<LuauScriptComponent>(); sc && !e.Has<MeshRendererComponent>())
        return Python::IsPythonScript(sc->ScriptPath) ? Icon::PythonMono : Icon::ScriptMono;
    if (auto* mr = e.TryGet<MeshRendererComponent>()) {
        if (e.Has<RigidBodyComponent>() && e.Get<RigidBodyComponent>().Type == BodyType::Dynamic) return Icon::PhysicsBall;
        if (mr->MeshName == "Sphere") return Icon::SphereMono;
        if (mr->MeshName == "Plane") return Icon::PlaneMono;
        if (mr->MeshName == "Cube") return Icon::Cube;
        return Icon::MeshMono;
    }
    if (e.Has<ColliderComponent>()) return Icon::TriggerBox;
    return Icon::FolderColor;
}

const char* EditorApp::EntityType(Entity e) const {
    if (e.Has<CameraComponent>()) return "CameraActor";
    if (auto* l = e.TryGet<LightComponent>()) return l->Type == LightType::Directional ? "DirectionalLight" : "PointLight";
    if (e.Has<MeshRendererComponent>()) {
        if (auto* rb = e.TryGet<RigidBodyComponent>(); rb && rb->Type == BodyType::Dynamic) return "PhysicsActor";
        return "StaticMeshActor";
    }
    // A scripted body (a player or an NPC) is what Unreal calls a Pawn.
    if (e.Has<LuauScriptComponent>() && (e.Has<RigidBodyComponent>() || e.Has<ColliderComponent>())) return "Pawn";
    if (auto* c = e.TryGet<ColliderComponent>(); c && c->IsTrigger) return "TriggerVolume";
    if (e.Has<ColliderComponent>()) return "BlockingVolume";
    if (e.Has<LuauScriptComponent>()) return "ScriptActor";
    return "Folder";
}

// The option list for a combo, with `current` appended when it isn't one of
// the options (a missing file). Only that rare case copies the list.
const std::vector<std::string>& EditorApp::OptionsWith(const std::vector<std::string>& options, const std::string& current, int& index) {
    const auto it = std::find(options.begin(), options.end(), current);
    if (it != options.end()) { index = (int)(it - options.begin()); return options; }
    m_ComboScratch = options;
    m_ComboScratch.push_back(current);
    index = (int)m_ComboScratch.size() - 1;
    return m_ComboScratch;
}

void EditorApp::RefreshProjectFiles(bool force) {
    const double now = GetTime().TotalTime;
    if (!force && now - m_FileScanTime < 2.0) return;
    m_FileScanTime = now;
    m_ModelFiles = ProjectFiles("Models", {".obj", ".glb", ".gltf"});
    m_ModelNames.clear();
    m_ModelIcons.clear();
    for (const std::string& m : m_ModelFiles) {
        m_ModelNames.push_back(fs::path(m).stem().string());
        m_ModelIcons.push_back(Icon::MeshMono);
    }
    m_TextureFiles = ProjectFiles("Textures", {".tga", ".bmp", ".png", ".jpg", ".jpeg"});
    m_MeshOptions = {"Cube", "Sphere", "Plane"};
    m_MeshOptions.insert(m_MeshOptions.end(), m_ModelFiles.begin(), m_ModelFiles.end());
    m_TextureOptions = {"None", "Checker", "White"};
    m_TextureOptions.insert(m_TextureOptions.end(), m_TextureFiles.begin(), m_TextureFiles.end());
    m_NormalMapOptions = {"None"};
    m_NormalMapOptions.insert(m_NormalMapOptions.end(), m_TextureFiles.begin(), m_TextureFiles.end());
    m_SceneFiles = ProjectFiles("Scenes", {".scene"});
    m_ScriptFiles = ProjectFiles("Scripts", {".luau", ".py"});

    // Content Browser items (folders = the first path component).
    m_ContentItems.clear();
    auto add = [&](const std::vector<std::string>& files, Icon icon, const Vec4& color, const char* type) {
        for (const std::string& f : files) m_ContentItems.push_back({f, fs::path(f).stem().string(), icon, color, type});
    };
    add(m_SceneFiles, Icon::Level, kLevelColor, "Level");
    for (const std::string& f : m_ScriptFiles) {
        const bool py = Python::IsPythonScript(f);
        m_ContentItems.push_back({f, fs::path(f).stem().string(), py ? Icon::PythonMono : Icon::ScriptMono, py ? kPythonColor : kScriptColor,
                                  py ? "Python Script" : "Luau Script"});
    }
    add(m_ModelFiles, Icon::MeshMono, kMeshColor, "Static Mesh");
    add(m_TextureFiles, Icon::WorldMono, kTextureColor, "Texture");
    m_ContentFolders.clear();
    for (const ContentItem& item : m_ContentItems) {
        const std::string folder = fs::path(item.Path).parent_path().generic_string();
        if (!folder.empty() && std::find(m_ContentFolders.begin(), m_ContentFolders.end(), folder) == m_ContentFolders.end())
            m_ContentFolders.push_back(folder);
    }
    std::sort(m_ContentFolders.begin(), m_ContentFolders.end());
    if (m_ContentSelected >= (int)m_ContentItems.size()) m_ContentSelected = -1;
}

// =============================================================================
// Outliner
// =============================================================================
void EditorApp::DrawExplorer(UIContext& ui, float x, float y, float w, float h) {
    bool open = true;
    ui.BeginDock("Outliner", Icon::OutlinerList, x, y, w, h, &open);
    if (!open) { m_Settings.ShowExplorer = false; m_Settings.Save(); }
    UIRenderer& r = ui.Renderer();
    const UIStyle& st = ui.Style;
    Scene& scene = *GetScene();
    Registry& reg = scene.GetRegistry();
    const bool edit = !m_Playing;

    // ---- toolbar: search, add folder ----
    float cy = y + DockHeader + 5;
    ui.SearchBox("explorer_filter", m_ExplorerFilter, x + 8, cy, w - 16 - 30, 24, "Search...");
    if (ui.IconButton(Icon::AddFolder, x + w - 34, cy, 24, false, "Create a folder (empty actor) for grouping", edit)) SpawnEmpty("Folder");
    cy += 30;

    // ---- column header ----
    const float typeX = x + std::floor(w * 0.64f);
    const float headerH = 22.0f, footerH = 22.0f;
    r.Rect(x, cy, w, headerH, st.PanelHeader);
    r.IconImage(Icon::Visible, x + 7, cy + (headerH - 14) * 0.5f, 14, st.TextDim);
    r.Rect(x + 27, cy + 3, 1, headerH - 6, st.Background);
    r.Text(x + 34, cy + (headerH - r.LineHeight(0.92f)) * 0.5f, "Item Label", st.Text, 0.92f);
    r.IconImage(Icon::CaretUp, x + 38 + r.TextWidth("Item Label", 0.92f), cy + (headerH - 8) * 0.5f, 8, st.TextDim);
    r.Rect(typeX - 6, cy + 3, 1, headerH - 6, st.Background);
    r.Text(typeX, cy + (headerH - r.LineHeight(0.92f)) * 0.5f, "Type", st.Text, 0.92f);
    cy += headerH;
    const float listY = cy, listH = std::max(0.0f, y + h - footerH - cy);

    // Rows: the level, the entity tree, Lighting. Built into reused member
    // vectors every frame (no allocations once warm).
    auto& rows = m_ExplorerRows;
    rows.clear();
    rows.push_back({{}, 0, true, ExplorerRow::Workspace});
    size_t actorCount = 0;
    if (!m_ExplorerFilter.empty()) {
        reg.EachEntity([&](EntityID id) {
            ++actorCount;
            if (ContainsNoCase(reg.Get<NameComponent>(id).Name, m_ExplorerFilter)) rows.push_back({id, 1, false, ExplorerRow::Object});
        });
    } else {
        reg.EachEntity([&](EntityID) { ++actorCount; });
        if (!m_Collapsed.count(0xFFFFFFFFu)) {
            // Children lists in compressed form (CSR): m_TreeFirst[p]..m_TreeFirst[p+1]
            // indexes m_TreeChildren for the entity with index p.
            u32 slots = 0;
            reg.EachEntity([&](EntityID id) { slots = std::max(slots, id.Index + 1); });
            m_TreeFirst.assign((size_t)slots + 1, 0);
            m_TreeRoots.clear();
            reg.EachEntity([&](EntityID id) {
                const EntityID parent = reg.Get<TransformComponent>(id).Parent;
                if (parent.IsNull() || !reg.IsValid(parent)) m_TreeRoots.push_back(id);
                else ++m_TreeFirst[parent.Index + 1];
            });
            for (u32 i = 0; i < slots; ++i) m_TreeFirst[i + 1] += m_TreeFirst[i];
            m_TreeChildren.resize(m_TreeFirst[slots]);
            m_TreeCursor.assign(m_TreeFirst.begin(), m_TreeFirst.end() - 1);
            reg.EachEntity([&](EntityID id) {
                const EntityID parent = reg.Get<TransformComponent>(id).Parent;
                if (!parent.IsNull() && reg.IsValid(parent)) m_TreeChildren[m_TreeCursor[parent.Index]++] = id;
            });
            // Depth-first walk with an explicit stack (deep hierarchies can't overflow the call stack).
            m_TreeStack.clear();
            for (auto it = m_TreeRoots.rbegin(); it != m_TreeRoots.rend(); ++it) m_TreeStack.push_back({*it, 1});
            while (!m_TreeStack.empty()) {
                const auto [id, depth] = m_TreeStack.back();
                m_TreeStack.pop_back();
                const u32 begin = m_TreeFirst[id.Index], end = m_TreeFirst[id.Index + 1];
                rows.push_back({id, (u16)depth, end > begin, ExplorerRow::Object});
                if (end > begin && !m_Collapsed.count(id.Index) && depth < 64)
                    for (u32 c = end; c-- > begin;) m_TreeStack.push_back({m_TreeChildren[c], depth + 1});
            }
        }
    }
    rows.push_back({{}, 1, false, ExplorerRow::Lighting});

    // Scroll
    const float content = rows.size() * RowH;
    if (ui.IsHovered(x, listY, w, listH)) m_ExplorerScroll -= Input::GetScrollDelta() * RowH * 3;
    // Keep the selection visible when it changes from the viewport.
    if (m_Selected != m_ExplorerLastSelected && m_Selected) {
        for (size_t i = 0; i < rows.size(); ++i) {
            if (rows[i].Kind != ExplorerRow::Object || rows[i].Id != m_Selected) continue;
            const float rowTop = i * RowH;
            if (rowTop < m_ExplorerScroll) m_ExplorerScroll = rowTop;
            if (rowTop + RowH > m_ExplorerScroll + listH) m_ExplorerScroll = rowTop + RowH - listH;
        }
    }
    m_ExplorerLastSelected = m_Selected;
    m_ExplorerScroll = Clamp(m_ExplorerScroll, 0.0f, std::max(0.0f, content - listH));

    r.Rect(x, listY, w, listH, st.Background);
    r.PushClip(x, listY, w, listH);
    const Vec2 mouse = ui.MousePos();
    const int first = std::max(0, (int)(m_ExplorerScroll / RowH));
    const int last = std::min((int)rows.size(), first + (int)(listH / RowH) + 2);
    // Zebra stripes fill the whole list, also below the last row.
    for (int i = first; i < first + (int)(listH / RowH) + 2; ++i)
        if (i % 2 == 1) r.Rect(x, listY + i * RowH - m_ExplorerScroll, w, RowH, st.PanelAlt);
    int dropRow = -1;
    for (int i = first; i < last; ++i) {
        const ExplorerRow& row = rows[i];
        const float ry = listY + i * RowH - m_ExplorerScroll;
        const float indent = 34.0f + row.Depth * 14.0f;
        const bool hovered = ui.IsHovered(x, ry, w, RowH);
        Entity e = row.Kind == ExplorerRow::Object ? scene.GetEntity(row.Id) : Entity();
        const bool selected = (row.Kind == ExplorerRow::Object && row.Id == m_Selected) || (row.Kind == ExplorerRow::Lighting && m_LightingSelected);
        if (row.Kind == ExplorerRow::Workspace) r.Rect(x, ry, w, RowH, st.PanelHeader);
        if (selected) r.Rect(x, ry, w, RowH, st.Selection);
        else if (hovered) r.Rect(x, ry, w, RowH, st.HoverFill);
        const Vec4 textColor = selected ? st.TextBright : st.Text;

        // Visibility (eye) column: meshes can be hidden in the editor.
        bool consumed = false;   // the click went to the eye or the caret, not the row
        if (auto* mr = e ? e.TryGet<MeshRendererComponent>() : nullptr) {
            const bool eyeHov = ui.IsHovered(x + 3, ry, 22, RowH);
            if (eyeHov && ui.MousePressed() && edit) {
                RecordUndo();
                mr->Visible = !mr->Visible;
                consumed = true;
            }
            if (mr->Visible || eyeHov || selected)
                r.IconImage(Icon::Visible, x + 7, ry + (RowH - 14) * 0.5f, 14,
                            !mr->Visible ? st.TextDisabled : eyeHov ? st.TextBright : selected ? st.TextBright : st.Text);
            if (eyeHov) ui.ShowTooltip(mr->Visible ? "Hide in the editor" : "Show in the editor");
        }

        // expand caret
        if (row.HasChildren && m_ExplorerFilter.empty()) {
            const u32 key = row.Kind == ExplorerRow::Workspace ? 0xFFFFFFFFu : row.Id.Index;
            const bool collapsed = m_Collapsed.count(key) > 0;
            r.IconImage(collapsed ? Icon::CaretRight : Icon::CaretDown, x + indent - 13, ry + (RowH - 9) * 0.5f, 9, textColor);
            if (ui.IsClicked(x + indent - 16, ry, 16, RowH)) {
                if (collapsed) m_Collapsed.erase(key); else m_Collapsed.insert(key);
                consumed = true;
            }
        }
        const Icon icon = row.Kind == ExplorerRow::Workspace ? Icon::Level : row.Kind == ExplorerRow::Lighting ? Icon::SunMono : EntityIcon(e);
        const bool colored = icon == Icon::Level || icon == Icon::FolderColor;
        r.IconImage(icon, x + indent, ry + (RowH - 15) * 0.5f, 15, colored ? Vec4(1.0f) : textColor);
        const float tx = x + indent + 21;
        const std::string_view name = row.Kind == ExplorerRow::Workspace ? std::string_view(scene.GetName())
                                    : row.Kind == ExplorerRow::Lighting ? std::string_view("Lighting") : std::string_view(e.GetName());
        const float textY = ry + (RowH - r.LineHeight()) * 0.5f;

        if (row.Kind == ExplorerRow::Object && m_RenameEntity == row.Id) {
            const std::string id = "rename_entity";
            if (!ui.IsActive(id)) ui.SetFocus(id, m_RenameText);
            if (ui.InputText(id, m_RenameText, tx - 3, ry + 1, typeX - tx - 4, RowH - 2)) {
                if (!m_RenameText.empty() && m_RenameText != e.GetName()) { RecordUndo(); scene.GetEntity(row.Id).Get<NameComponent>().Name = m_RenameText; }
                m_RenameEntity = {};
            } else if (!ui.IsActive(id)) {
                m_RenameEntity = {};   // cancelled (Esc)
            }
        } else {
            const float maxW = typeX - tx - 10;
            if (row.Kind == ExplorerRow::Workspace) {
                const float suffix = r.TextWidth(" (Editor)");
                TextFit(r, tx, textY, name, textColor, maxW - suffix);
                const float end = tx + std::min(r.TextWidth(name), std::max(0.0f, maxW - suffix));
                if (r.TextWidth(name) + suffix <= maxW) r.Text(end + 4, textY, "(Editor)", selected ? st.TextBright : st.TextDim);
            } else {
                TextFit(r, tx, textY, name, textColor, maxW);
            }
        }
        // Type column.
        const char* type = row.Kind == ExplorerRow::Workspace ? "World" : row.Kind == ExplorerRow::Lighting ? "Environment" : EntityType(e);
        TextFit(r, typeX, textY, type, selected ? st.TextBright : st.TextDim, x + w - typeX - 10);

        if (!hovered || consumed) continue;
        if (m_Dragging && row.Kind != ExplorerRow::Lighting) dropRow = i;
        if (ui.MousePressed()) {
            if (row.Kind == ExplorerRow::Object) {
                Select(row.Id);
                if (ui.IsDoubleClicked(x, ry, w, RowH) && !m_Playing) { m_RenameEntity = row.Id; m_RenameText = e.GetName(); }
                else { m_DragEntity = row.Id; m_DragStart = mouse; m_Dragging = false; }
            } else if (row.Kind == ExplorerRow::Lighting) {
                m_Selected = {};
                m_LightingSelected = true;
            } else {
                m_Selected = {};
                m_LightingSelected = false;
            }
        }
        if (row.Kind == ExplorerRow::Object && ui.IsRightClicked(x, ry, w, RowH)) {
            Select(row.Id);
            m_ContextEntity = row.Id;
            ui.OpenPopup("entity");
        }
    }

    // Drag and drop to re-parent.
    if (m_DragEntity && ui.MouseDown() && !m_Dragging && Length(mouse - m_DragStart) > 6.0f && !m_Playing) m_Dragging = true;
    if (m_Dragging) {
        if (dropRow >= 0) {
            const float ry = listY + dropRow * RowH - m_ExplorerScroll;
            r.RectOutline(x + 1, ry, w - 2, RowH, st.Primary, 1.5f, 2);
        }
        if (Entity d = scene.GetEntity(m_DragEntity)) {
            const std::string label = "Move " + d.GetName();
            r.Rect(mouse.x + 12, mouse.y + 8, r.TextWidth(label, 0.92f) + 14, r.LineHeight(0.92f) + 8, st.Popup, 3);
            r.RectOutline(mouse.x + 12, mouse.y + 8, r.TextWidth(label, 0.92f) + 14, r.LineHeight(0.92f) + 8, st.Separator, 1, 3);
            r.Text(mouse.x + 19, mouse.y + 12, label, st.Text, 0.92f);
        }
    }
    if (!ui.MouseDown()) {
        if (m_Dragging && dropRow >= 0) {
            Entity child = scene.GetEntity(m_DragEntity);
            Entity parent = rows[dropRow].Kind == ExplorerRow::Object ? scene.GetEntity(rows[dropRow].Id) : Entity();
            if (child && (!parent || parent.GetID() != child.GetID()) && child.Transform().Parent != (parent ? parent.GetID() : EntityID())) {
                RecordUndo();
                Reparent(child, parent);
                m_Status = parent ? "Moved '" + child.GetName() + "' into '" + parent.GetName() + "'" : "Moved '" + child.GetName() + "' to the level root";
            }
        }
        m_Dragging = false;
        m_DragEntity = {};
    }
    r.PopClip();
    ui.Scrollbar("explorer_scroll", x + w - 9, listY, listH, content, m_ExplorerScroll);

    // ---- footer ----
    const float fy = y + h - footerH;
    r.Rect(x, fy, w, footerH, st.PanelHeader);
    const std::string footer = Format("{} actors{}", actorCount, scene.GetEntity(m_Selected) ? " (1 selected)" : "");
    r.Text(x + 10, fy + (footerH - r.LineHeight(0.92f)) * 0.5f, footer, st.Text, 0.92f);
    ui.EndDock();
}

void EditorApp::DrawEntityContextMenu(UIContext& ui) {
    if (!ui.BeginPopup("entity", 240.0f)) return;
    Entity e = GetScene()->GetEntity(m_ContextEntity);
    const bool edit = !m_Playing && (bool)e;
    ui.MenuHeading("EDIT");
    if (ui.MenuItem("Rename", "F2", false, edit)) { m_RenameEntity = m_ContextEntity; m_RenameText = e.GetName(); }
    if (ui.MenuItem("Duplicate", "Ctrl+D", false, edit)) { Select(m_ContextEntity); DuplicateSelected(); }
    if (ui.MenuItem("Delete", "Delete", false, edit)) { Select(m_ContextEntity); DeleteSelected(); }
    ui.MenuHeading("HIERARCHY");
    if (ui.MenuItem("Group", "Ctrl+G", false, edit)) { Select(m_ContextEntity); GroupSelected(); }
    if (ui.MenuItem("Move to Level Root", "", false, edit && e && !e.Transform().Parent.IsNull())) { RecordUndo(); Reparent(e, Entity()); }
    if (ui.MenuItem("Add Cube Inside", "", false, edit)) {
        Entity parent = e;
        Entity part = SpawnPrimitive("Cube", false);
        if (part && parent) Reparent(part, parent);
    }
    ui.MenuHeading("VIEW");
    if (ui.MenuItem("Focus", "F", false, (bool)e)) { Select(m_ContextEntity); FocusSelected(); }
    if (e && e.Has<LuauScriptComponent>() && ui.MenuItem("Edit Script")) OpenScript(e.Get<LuauScriptComponent>().ScriptPath);
    ui.EndPopup();
}

// =============================================================================
// Details
// =============================================================================
void EditorApp::DrawProperties(UIContext& ui, float x, float y, float w, float h) {
    bool open = true;
    ui.BeginDock("Details", Icon::DetailsPencil, x, y, w, h, &open);
    if (!open) { m_Settings.ShowProperties = false; m_Settings.Save(); }
    ui.ConsumeActivated();   // only count activations of the fields below
    UIRenderer& r = ui.Renderer();
    const UIStyle& st = ui.Style;
    Scene& scene = *GetScene();
    const bool edit = !m_Playing;
    Entity sel = scene.GetEntity(m_Selected);

    // ---- header: actor icon, name, + Add ----
    float cy = y + DockHeader + 6;
    if (sel && !m_LightingSelected) {
        r.IconImage(EntityIcon(sel), x + 9, cy + 3, 18, EntityIcon(sel) == Icon::FolderColor ? Vec4(1.0f) : st.Text);
        const float addW = 62.0f;
        std::string name = sel.GetName();
        if (ui.InputText("prop_name", name, x + 33, cy, w - 33 - addW - 14, 24) && edit && !name.empty()) {
            RecordUndo();
            sel.Get<NameComponent>().Name = name;
        }
        ui.ConsumeActivated();
        const float ax = x + w - addW - 8;
        const bool hov = edit && ui.IsHovered(ax, cy, addW, 24);
        r.Rect(ax, cy, addW, 24, hov ? st.Hover : st.Button, st.Rounding);
        r.IconImage(Icon::AddGreen, ax + 7, cy + 5, 14, edit ? Vec4(1.0f) : st.TextDisabled);
        r.Text(ax + 26, cy + (24 - r.LineHeight()) * 0.5f, "Add", edit ? (hov ? st.TextBright : st.Text) : st.TextDisabled);
        if (hov) ui.ShowTooltip("Add a component");
        if (hov && ui.MousePressed()) ui.OpenPopup("addcomp", ax, cy + 26);
        cy += 32;
    } else if (m_LightingSelected) {
        r.IconImage(Icon::SunMono, x + 9, cy + 3, 18, st.Text);
        r.Text(x + 33, cy + (24 - r.LineHeight()) * 0.5f, "Lighting", st.TextBright);
        r.Text(x + w - 10 - r.TextWidth("Environment", 0.92f), cy + (24 - r.LineHeight(0.92f)) * 0.5f, "Environment", st.TextDim, 0.92f);
        cy += 32;
    }
    // ---- search ----
    ui.SearchBox("details_filter", m_DetailsFilter, x + 8, cy, w - 16, 24, "Search");
    cy += 32;
    r.Rect(x, cy - 2, w, 1, st.Background);

    const float top = cy;
    const float viewH = std::max(0.0f, y + h - top);
    if (ui.IsHovered(x, top, w, viewH)) m_PropertiesScroll -= Input::GetScrollDelta() * DetailRowH * 3;
    m_PropertiesScroll = std::max(0.0f, m_PropertiesScroll);
    r.PushClip(x, top, w, viewH);
    cy = top - m_PropertiesScroll;
    const float labelW = std::max(100.0f, std::floor(w * 0.4f));
    const float resetW = 22.0f;
    const float vx = x + labelW + 6, vw = w - labelW - 6 - resetW - 8;
    const std::string_view filter = m_DetailsFilter;

    auto undo = [&] { if (ui.ConsumeActivated()) RecordUndo(); };
    auto visible = [&](std::string_view text) { return filter.empty() || ContainsNoCase(text, filter); };
    // Row background + label; every row has a divider line and the name / value split.
    auto rowBegin = [&](std::string_view text) {
        r.Rect(x, cy + DetailRowH - 1, w, 1, st.PanelAlt);
        r.Rect(x + labelW, cy, 1, DetailRowH - 1, st.PanelAlt);
        TextFit(r, x + 22, cy + (DetailRowH - r.LineHeight()) * 0.5f, text, st.Text, labelW - 28);
    };
    const float fieldY = 3.0f, fieldH = DetailRowH - 6.0f;
    auto rowEnd = [&] { cy += DetailRowH; };
    // Reset-to-default arrow at the right edge (shown while the value differs).
    auto resetButton = [&](const std::string& id, bool differs) {
        if (!differs || !edit) return false;
        return ui.IconButton(Icon::Reset, x + w - resetW - 4, cy + (DetailRowH - 18) * 0.5f, 18, false, "Reset to default") && !id.empty();
    };
    // Category header; returns true when expanded. `remove` adds a remove button.
    auto category = [&](const std::string& name, bool* remove = nullptr) {
        const bool closed = m_ClosedCategories.count(name) > 0;
        const float hh = 26.0f;
        r.Rect(x, cy, w, hh, st.PanelHeader);
        r.Rect(x, cy + hh - 1, w, 1, st.Background);
        r.IconImage(closed ? Icon::CaretRight : Icon::CaretDown, x + 8, cy + (hh - 9) * 0.5f, 9, st.Text);
        r.Text(x + 22, cy + (hh - r.LineHeight(0.95f, Font::Bold)) * 0.5f, name, st.TextBright, 0.95f, Font::Bold);
        if (remove && edit && ui.IconButton(Icon::TrashMono, x + w - 28, cy + 4, 18, false, "Remove " + name)) *remove = true;
        else if (ui.IsClicked(x, cy, w - 34, hh)) { if (closed) m_ClosedCategories.erase(name); else m_ClosedCategories.insert(name); }
        cy += hh;
        return !closed;
    };
    auto floatRow = [&](const std::string& text, const std::string& id, float value, float speed, const char* fmt, float mn, float mx, float& out) {
        if (!visible(text)) return false;
        rowBegin(text);
        bool changed = ui.DragFloat(id, value, vx, cy + fieldY, vw, fieldH, speed, fmt, nullptr, mn, mx);
        undo();
        rowEnd();
        if (changed && edit) { out = value; return true; }
        return false;
    };
    auto vec3Row = [&](const std::string& text, const std::string& id, Vec3 value, float speed, const char* fmt, float mn, float mx, Vec3& out,
                       const Vec3* defaultValue = nullptr) {
        if (!visible(text)) return false;
        rowBegin(text);
        const float fw = (vw - 6) / 3.0f;
        const Vec4* colors[3] = {&st.AxisX, &st.AxisY, &st.AxisZ};
        const char* axes[3] = {"X", "Y", "Z"};
        bool changed = false;
        for (int i = 0; i < 3; ++i) {
            changed |= ui.DragFloat(id + "_" + axes[i], value[i], vx + i * (fw + 3), cy + fieldY, fw, fieldH, speed, fmt, colors[i], mn, mx);
            undo();
        }
        if (defaultValue && resetButton(id, LengthSq(value - *defaultValue) > 1e-8f)) {
            RecordUndo();
            value = *defaultValue;
            changed = true;
        }
        rowEnd();
        if (changed && edit) { out = value; return true; }
        return false;
    };
    auto boolRow = [&](const std::string& text, const std::string& id, bool value, bool& out) {
        if (!visible(text)) return false;
        rowBegin(text);
        const bool changed = ui.CheckboxAt(id, value, vx, cy + (DetailRowH - 16) * 0.5f, 16);
        ui.ConsumeActivated();
        rowEnd();
        if (changed && edit) { RecordUndo(); out = value; return true; }
        return false;
    };
    auto comboRow = [&](const std::string& text, const std::string& id, int value, const std::vector<std::string>& options, int& out) {
        if (!visible(text)) return false;
        rowBegin(text);
        const bool changed = ui.Combo(id, value, options, vx, cy + fieldY, vw, fieldH);
        ui.ConsumeActivated();
        rowEnd();
        if (changed && edit) { RecordUndo(); out = value; return true; }
        return false;
    };
    auto colorRow = [&](const std::string& text, const std::string& id, Vec3 value, int paletteTarget, Vec3& out) {
        if (!visible(text)) return false;
        rowBegin(text);
        const float sw = 34.0f;
        r.Rect(vx, cy + fieldY, sw, fieldH, {value.x, value.y, value.z, 1}, 3);
        r.RectOutline(vx, cy + fieldY, sw, fieldH, st.FieldBorder, 1, 3);
        if (edit && ui.IsClicked(vx, cy + fieldY, sw, fieldH)) {
            m_PaletteTarget = paletteTarget;
            m_PaletteEntity = m_Selected;
            m_PaletteAnchor = {vx, cy + DetailRowH};
        }
        const float fw = (vw - sw - 9) / 3.0f;
        Vec3 c255 = value * 255.0f;
        const Vec4* colors[3] = {&st.AxisX, &st.AxisY, &st.AxisZ};
        const char* axes[3] = {"R", "G", "B"};
        bool changed = false;
        for (int i = 0; i < 3; ++i) {
            changed |= ui.DragFloat(id + "_" + axes[i], c255[i], vx + sw + 6 + i * (fw + 1.5f), cy + fieldY, fw, fieldH, 1.0f, "%.0f", colors[i], 0.0f, 255.0f);
            undo();
        }
        rowEnd();
        if (changed && edit) { out = c255 / 255.0f; return true; }
        return false;
    };

    if (m_LightingSelected) {
        DrawEnvironmentProperties(ui, x, cy, w);
    } else if (!sel) {
        r.Text(x + (w - r.TextWidth("Select an object to view details.")) * 0.5f, cy + 24, "Select an object to view details.", st.TextDim);
        cy += 60;
    } else {
        Entity e = sel;
        // ---- Transform ----
        auto& t = e.Transform();
        if (category("Transform")) {
            Vec3 v;
            const Vec3 zero(0.0f), one(1.0f);
            if (vec3Row("Location", "pos", t.Position, 0.05f, "%.2f", -1e6f, 1e6f, v, &zero)) { t.Position = v; t.PrevPosition = v; }
            const bool rotActive = ui.IsActive("rot_X") || ui.IsActive("rot_Y") || ui.IsActive("rot_Z");
            if (m_EulerEntity != e.GetID() || !rotActive) { m_EulerCache = t.GetEulerDegrees(); m_EulerEntity = e.GetID(); }
            if (vec3Row("Rotation", "rot", m_EulerCache, 0.5f, "%.1f", -1e5f, 1e5f, v, &zero)) { m_EulerCache = v; t.SetEulerDegrees(v); }
            if (vec3Row("Scale", "scale", t.Scale, 0.02f, "%.2f", 0.01f, 1e5f, v, &one)) t.Scale = v;
            if (visible("Parent")) {
                rowBegin("Parent");
                Entity parent = scene.GetEntity(t.Parent);
                r.Text(vx + 2, cy + (DetailRowH - r.LineHeight()) * 0.5f, parent ? parent.GetName() : "(level root)", parent ? st.Text : st.TextDim);
                rowEnd();
            }
        }

        // ---- Static Mesh + Materials ----
        if (auto* mr = e.TryGet<MeshRendererComponent>()) {
            bool remove = false;
            if (category("Static Mesh", &remove)) {
                RefreshProjectFiles();
                int mi = 0;
                const std::vector<std::string>& meshes = OptionsWith(m_MeshOptions, mr->MeshName, mi);
                if (comboRow("Static Mesh", "prop_mesh", mi, meshes, mi)) {
                    mr->MeshName = meshes[mi];
                    mr->MeshAsset = scene.GetAssets().GetMesh(mr->MeshName);
                }
                bool vis;
                if (boolRow("Visible", "visible", mr->Visible, vis)) mr->Visible = vis;
            }
            if (!remove && category("Materials")) {
                Vec3 c;
                if (colorRow("Color", "tint", Vec3(mr->Tint.x, mr->Tint.y, mr->Tint.z), 1, c)) mr->Tint = {c.x, c.y, c.z, mr->Tint.w};

                // A model with its own materials (glTF): show its slots; the
                // checkbox switches to this object's own material instead.
                const bool hasModelMaterials = mr->MeshAsset && mr->MeshAsset->HasMaterials();
                bool b;
                if (hasModelMaterials && boolRow("Model Materials", "meshmats", mr->UseMeshMaterials, b)) mr->UseMeshMaterials = b;
                if (hasModelMaterials && mr->UseMeshMaterials) {
                    const auto& slots = mr->MeshAsset->GetMaterials();
                    for (size_t k = 0; k < slots.size(); ++k) {
                        const std::string label = "Element " + std::to_string(k);
                        if (!visible(label) && !visible(slots[k]->Name)) continue;
                        rowBegin(label);
                        const Material& m = *slots[k];
                        std::string maps;
                        auto add = [&](const char* n, bool on) { if (on) maps += maps.empty() ? n : std::string(" + ") + n; };
                        add("Base", (bool)m.AlbedoMap);
                        add("Normal", (bool)m.NormalMap);
                        add("ORM", m.MetallicRoughnessMap || m.OcclusionMap);
                        add("Emissive", (bool)m.EmissiveMap);
                        const float ty = cy + (DetailRowH - r.LineHeight()) * 0.5f;
                        const float nameW = r.TextWidth(m.Name.c_str());
                        TextFit(r, vx + 2, ty, m.Name, st.Text, vw * 0.55f);
                        std::string info = maps.empty() ? "no textures" : maps;
                        if (m.Blend != AlphaMode::Opaque) info += std::string(", ") + AlphaModeName(m.Blend);
                        if (m.DoubleSided) info += ", two-sided";
                        TextFit(r, vx + std::min(nameW, vw * 0.55f) + 10, ty, info, st.TextDim, vw - std::min(nameW, vw * 0.55f) - 12);
                        rowEnd();
                    }
                }

                // Material edits get an own copy (materials are shared between objects with equal settings).
                auto ownMaterial = [&] {
                    if (!mr->MaterialAsset) mr->MaterialAsset = CreateRef<Material>();
                    else mr->MaterialAsset = CreateRef<Material>(*mr->MaterialAsset);
                };
                if (mr->MaterialAsset && !(hasModelMaterials && mr->UseMeshMaterials)) {
                    const Material& mat = *mr->MaterialAsset;
                    float f;
                    int mode = (int)mat.Blend;
                    if (comboRow("Blend Mode", "blendmode", mode, {"Opaque", "Masked", "Translucent"}, mode)) {
                        ownMaterial();
                        mr->MaterialAsset->Blend = (AlphaMode)mode;
                    }
                    if (mr->MaterialAsset->Blend == AlphaMode::Translucent &&
                        floatRow("Opacity", "opacity", mr->Tint.w, 0.005f, "%.2f", 0.0f, 1.0f, f))
                        mr->Tint.w = f;
                    if (mr->MaterialAsset->Blend == AlphaMode::Masked &&
                        floatRow("Opacity Mask Clip", "cutoff", mr->MaterialAsset->AlphaCutoff, 0.005f, "%.2f", 0.0f, 1.0f, f)) {
                        ownMaterial();
                        mr->MaterialAsset->AlphaCutoff = f;
                    }
                    if (floatRow("Roughness", "rough", mr->MaterialAsset->Roughness, 0.005f, "%.2f", 0.0f, 1.0f, f)) { ownMaterial(); mr->MaterialAsset->Roughness = f; }
                    if (floatRow("Metallic", "metal", mr->MaterialAsset->Metallic, 0.005f, "%.2f", 0.0f, 1.0f, f)) { ownMaterial(); mr->MaterialAsset->Metallic = f; }
                    const std::string& cur = mr->MaterialAsset->AlbedoMap ? mr->MaterialAsset->AlbedoMap->GetPath() : m_TextureOptions[0];
                    int ti = 0;
                    const std::vector<std::string>& textures = OptionsWith(m_TextureOptions, cur.empty() ? m_TextureOptions[0] : cur, ti);
                    if (comboRow("Texture", "prop_tex", ti, textures, ti)) {
                        ownMaterial();
                        mr->MaterialAsset->AlbedoMap = ti == 0 ? nullptr : scene.GetAssets().GetTexture(textures[ti]);
                    }
                    const std::string& curN = mr->MaterialAsset->NormalMap ? mr->MaterialAsset->NormalMap->GetPath() : m_NormalMapOptions[0];
                    int ni = 0;
                    const std::vector<std::string>& normals = OptionsWith(m_NormalMapOptions, curN.empty() ? m_NormalMapOptions[0] : curN, ni);
                    if (comboRow("Normal Map", "prop_nrm", ni, normals, ni)) {
                        ownMaterial();
                        mr->MaterialAsset->NormalMap = ni == 0 ? nullptr : scene.GetAssets().GetTexture(normals[ni], false);
                    }
                    if (mr->MaterialAsset->NormalMap &&
                        floatRow("Normal Strength", "nrmscale", mr->MaterialAsset->NormalScale, 0.01f, "%.2f", 0.0f, 4.0f, f)) {
                        ownMaterial();
                        mr->MaterialAsset->NormalScale = f;
                    }
                    if ((mr->MaterialAsset->AlbedoMap || mr->MaterialAsset->NormalMap) && visible("Tiling")) {
                        rowBegin("Tiling");
                        Vec3 tiling(mr->MaterialAsset->Tiling.x, mr->MaterialAsset->Tiling.y, 0.0f);
                        const float fw = (vw - 3) / 2.0f;
                        bool ch = ui.DragFloat("tile_X", tiling.x, vx, cy + fieldY, fw, fieldH, 0.05f, "%.2f", &st.AxisX, 0.01f, 1000.0f); undo();
                        ch |= ui.DragFloat("tile_Y", tiling.y, vx + fw + 3, cy + fieldY, fw, fieldH, 0.05f, "%.2f", &st.AxisY, 0.01f, 1000.0f); undo();
                        rowEnd();
                        if (ch && edit) { ownMaterial(); mr->MaterialAsset->Tiling = {tiling.x, tiling.y}; }
                    }
                    Vec3 em;
                    const Vec3 curEm = mr->MaterialAsset->Emissive;
                    if (vec3Row("Emissive", "glow", curEm, 0.02f, "%.2f", 0.0f, 100.0f, em)) { ownMaterial(); mr->MaterialAsset->Emissive = em; }
                    if (boolRow("Two Sided", "twosided", mr->MaterialAsset->DoubleSided, b)) { ownMaterial(); mr->MaterialAsset->DoubleSided = b; }
                    if (boolRow("Cast Shadow", "shadow", mr->MaterialAsset->CastShadows, b)) { ownMaterial(); mr->MaterialAsset->CastShadows = b; }
                    if (boolRow("Unlit", "unlit", mr->MaterialAsset->Unlit, b)) { ownMaterial(); mr->MaterialAsset->Unlit = b; }
                }
            }
            if (remove) { RecordUndo(); e.Remove<MeshRendererComponent>(); }
        }

        // ---- Physics ----
        if (auto* rb = e.TryGet<RigidBodyComponent>()) {
            bool remove = false;
            if (category("Physics", &remove)) {
                int type = (int)rb->Type;
                if (comboRow("Body Type", "rb_type", type, {"Static", "Dynamic", "Kinematic"}, type)) rb->Type = (BodyType)type;
                float f;
                if (floatRow("Mass (kg)", "rb_mass", rb->Mass, 0.05f, "%.2f", 0.01f, 1e5f, f)) rb->Mass = f;
                if (floatRow("Bounciness", "rb_rest", rb->Restitution, 0.005f, "%.2f", 0.0f, 1.0f, f)) rb->Restitution = f;
                if (floatRow("Friction", "rb_fric", rb->Friction, 0.005f, "%.2f", 0.0f, 2.0f, f)) rb->Friction = f;
                if (floatRow("Linear Damping", "rb_damp", rb->LinearDamping, 0.002f, "%.3f", 0.0f, 10.0f, f)) rb->LinearDamping = f;
                if (floatRow("Gravity Scale", "rb_grav", rb->GravityScale, 0.01f, "%.2f", -10.0f, 10.0f, f)) rb->GravityScale = f;
                if (visible("Lock Position")) {
                    rowBegin("Lock Position");
                    const char* axes[3] = {"X", "Y", "Z"};
                    const u8 bits[3] = {RigidBodyComponent::LockX, RigidBodyComponent::LockY, RigidBodyComponent::LockZ};
                    for (int i = 0; i < 3; ++i) {
                        bool v = (rb->LockAxes & bits[i]) != 0;
                        const float bx = vx + i * 48.0f;
                        if (ui.CheckboxAt(std::string("lock") + axes[i], v, bx, cy + (DetailRowH - 16) * 0.5f, 16) && edit) {
                            RecordUndo();
                            rb->LockAxes = v ? u8(rb->LockAxes | bits[i]) : u8(rb->LockAxes & ~bits[i]);
                        }
                        ui.ConsumeActivated();
                        r.Text(bx + 21, cy + (DetailRowH - r.LineHeight()) * 0.5f, axes[i], st.Text);
                    }
                    rowEnd();
                }
            }
            if (remove) { RecordUndo(); e.Remove<RigidBodyComponent>(); }
        }
        if (auto* col = e.TryGet<ColliderComponent>()) {
            bool remove = false;
            if (category("Collision", &remove)) {
                int shape = (int)col->Shape;
                if (comboRow("Shape", "col_shape", shape, {"Box", "Sphere"}, shape)) col->Shape = (ColliderShape)shape;
                Vec3 v;
                float f;
                if (col->Shape == ColliderShape::Box) { if (vec3Row("Box Extent", "col_size", col->HalfExtents * 2.0f, 0.01f, "%.2f", 0.01f, 1e5f, v)) col->HalfExtents = v * 0.5f; }
                else if (floatRow("Radius", "col_rad", col->Radius, 0.01f, "%.2f", 0.01f, 1e5f, f)) col->Radius = f;
                if (vec3Row("Offset", "col_off", col->Offset, 0.01f, "%.2f", -1e5f, 1e5f, v)) col->Offset = v;
                bool b;
                if (boolRow("Trigger", "col_trig", col->IsTrigger, b)) col->IsTrigger = b;
            }
            if (remove) { RecordUndo(); e.Remove<ColliderComponent>(); }
        }

        // ---- Light ----
        if (auto* l = e.TryGet<LightComponent>()) {
            bool remove = false;
            if (category("Light", &remove)) {
                int type = l->Type == LightType::Directional ? 1 : 0;
                if (comboRow("Type", "light_type", type, {"Point", "Directional (Sun)"}, type)) l->Type = type == 1 ? LightType::Directional : LightType::Point;
                Vec3 c;
                if (colorRow("Light Color", "lcol", l->Color, 2, c)) l->Color = c;
                float f;
                if (floatRow("Intensity", "light_int", l->Intensity, 0.05f, "%.2f", 0.0f, 1000.0f, f)) l->Intensity = f;
                if (l->Type == LightType::Point) { if (floatRow("Attenuation Radius", "light_range", l->Range, 0.05f, "%.1f", 0.1f, 1000.0f, f)) l->Range = f; }
                else { bool b; if (boolRow("Cast Shadows", "light_shadow", l->CastShadows, b)) l->CastShadows = b; }
            }
            if (remove) { RecordUndo(); e.Remove<LightComponent>(); }
        }

        // ---- Camera ----
        if (auto* cam = e.TryGet<CameraComponent>()) {
            bool remove = false;
            if (category("Camera", &remove)) {
                int proj = cam->Settings.Type == Camera::Projection::Orthographic ? 1 : 0;
                if (comboRow("Projection Mode", "cam_proj", proj, {"Perspective", "Orthographic (2D)"}, proj))
                    cam->Settings.Type = proj ? Camera::Projection::Orthographic : Camera::Projection::Perspective;
                float f;
                if (proj == 0) { if (floatRow("Field of View", "cam_fov", Degrees(cam->Settings.FieldOfView), 0.2f, "%.0f", 10.0f, 150.0f, f)) cam->Settings.FieldOfView = Radians(f); }
                else if (floatRow("Ortho Width", "cam_ortho", cam->Settings.OrthoSize, 0.05f, "%.1f", 0.1f, 1000.0f, f)) cam->Settings.OrthoSize = f;
                if (floatRow("Near Clip", "cam_near", cam->Settings.NearClip, 0.005f, "%.2f", 0.001f, 100.0f, f)) cam->Settings.NearClip = f;
                if (floatRow("Far Clip", "cam_far", cam->Settings.FarClip, 1.0f, "%.0f", 1.0f, 100000.0f, f)) cam->Settings.FarClip = f;
                bool b;
                if (boolRow("Primary", "cam_primary", cam->Primary, b)) cam->Primary = b;
            }
            if (remove) { RecordUndo(); e.Remove<CameraComponent>(); }
        }

        // ---- Script ----
        if (auto* sc = e.TryGet<LuauScriptComponent>()) {
            bool remove = false;
            const bool py = Python::IsPythonScript(sc->ScriptPath);
            if (category(py ? "Python Script" : "Luau Script", &remove)) {
                RefreshProjectFiles();
                int si = 0;
                const std::vector<std::string>& scripts = OptionsWith(m_ScriptFiles, sc->ScriptPath, si);
                if (comboRow("Script", "script_path", si, scripts, si)) sc->ScriptPath = scripts[si];
                if (visible("Edit")) {
                    rowBegin("Edit");
                    const float bw = (vw - 4) / 2.0f;
                    if (ui.ButtonAt("Edit Here", vx, cy + fieldY, bw, fieldH)) OpenScript(sc->ScriptPath);
                    if (ui.ButtonAt("VS Code", vx + bw + 4, cy + fieldY, bw, fieldH)) LapisApp::OpenInVSCode(m_Project.Path(sc->ScriptPath));
                    rowEnd();
                }
            }
            if (remove) { RecordUndo(); e.Remove<LuauScriptComponent>(); }
        }
        cy += 12;
    }

    // Scroll range
    const float contentH = cy + m_PropertiesScroll - top + 8;
    r.PopClip();
    ui.Scrollbar("details_scroll", x + w - 9, top, viewH, contentH, m_PropertiesScroll);
    ui.EndDock();
}

void EditorApp::DrawEnvironmentProperties(UIContext& ui, float x, float& cy, float w) {
    UIRenderer& r = ui.Renderer();
    const UIStyle& st = ui.Style;
    Environment& env = GetScene()->Env;
    const float labelW = std::max(100.0f, std::floor(w * 0.4f));
    const float vx = x + labelW + 6, vw = w - labelW - 6 - 30;
    const bool edit = !m_Playing;
    const float fieldY = 3.0f, fieldH = DetailRowH - 6.0f;
    auto header = [&](const char* name) {
        r.Rect(x, cy, w, 26, st.PanelHeader);
        r.Rect(x, cy + 25, w, 1, st.Background);
        r.IconImage(Icon::CaretDown, x + 8, cy + 8.5f, 9, st.Text);
        r.Text(x + 22, cy + (26 - r.LineHeight(0.95f, Font::Bold)) * 0.5f, name, st.TextBright, 0.95f, Font::Bold);
        cy += 26;
    };
    auto label = [&](const char* t) {
        r.Rect(x, cy + DetailRowH - 1, w, 1, st.PanelAlt);
        r.Rect(x + labelW, cy, 1, DetailRowH - 1, st.PanelAlt);
        r.Text(x + 22, cy + (DetailRowH - r.LineHeight()) * 0.5f, t, st.Text);
    };
    auto colorRow = [&](const char* name, const std::string& id, Vec3& c) {
        if (!m_DetailsFilter.empty() && !ContainsNoCase(name, m_DetailsFilter)) return;
        label(name);
        // Linear HDR color, shown as 0-255 of the displayed (clamped) value.
        const float sw = 34.0f;
        const Vec3 shown = {std::sqrt(Clamp(c.x, 0.0f, 1.0f)), std::sqrt(Clamp(c.y, 0.0f, 1.0f)), std::sqrt(Clamp(c.z, 0.0f, 1.0f))};
        r.Rect(vx, cy + fieldY, sw, fieldH, {shown.x, shown.y, shown.z, 1}, 3);
        r.RectOutline(vx, cy + fieldY, sw, fieldH, st.FieldBorder, 1, 3);
        const float fw = (vw - sw - 9) / 3.0f;
        const Vec4* colors[3] = {&st.AxisX, &st.AxisY, &st.AxisZ};
        const char* axes[3] = {"R", "G", "B"};
        for (int i = 0; i < 3; ++i) {
            float v = c[i];
            if (ui.DragFloat(id + "_" + axes[i], v, vx + sw + 6 + i * (fw + 1.5f), cy + fieldY, fw, fieldH, 0.005f, "%.2f", colors[i], 0.0f, 20.0f) && edit) c[i] = v;
            if (ui.ConsumeActivated()) RecordUndo();
        }
        cy += DetailRowH;
    };
    auto floatRow = [&](const char* name, const std::string& id, float& value, float speed, const char* fmt, float mn, float mx) {
        if (!m_DetailsFilter.empty() && !ContainsNoCase(name, m_DetailsFilter)) return;
        label(name);
        float v = value;
        if (ui.DragFloat(id, v, vx, cy + fieldY, vw, fieldH, speed, fmt, nullptr, mn, mx) && edit) value = v;
        if (ui.ConsumeActivated()) RecordUndo();
        cy += DetailRowH;
    };
    header("Sky");
    colorRow("Zenith Color", "env_zenith", env.SkyZenith);
    colorRow("Horizon Color", "env_horizon", env.SkyHorizon);
    colorRow("Ground Color", "env_ground", env.SkyGround);
    header("Lighting");
    floatRow("Sky Light Intensity", "env_ambient", env.AmbientIntensity, 0.005f, "%.2f", 0.0f, 5.0f);
    floatRow("Reflections", "env_reflect", env.ReflectionIntensity, 0.005f, "%.2f", 0.0f, 5.0f);
    floatRow("Exposure", "env_exposure", env.Exposure, 0.005f, "%.2f", 0.05f, 10.0f);
    header("Fog");
    floatRow("Fog Density", "env_fog", env.FogDensity, 0.0002f, "%.4f", 0.0f, 0.5f);
    cy += 8;
    r.Text(x + 12, cy, "Saved with the level. The sun is the", st.TextDim, 0.92f);
    r.Text(x + 12, cy + 17, "Directional Light actor in the Outliner.", st.TextDim, 0.92f);
    cy += 40;
}

void EditorApp::DrawAddComponentMenu(UIContext& ui) {
    if (!ui.BeginPopup("addcomp", 250.0f)) return;
    Entity e = GetScene()->GetEntity(m_Selected);
    Scene& s = *GetScene();
    if (!e) { ui.MenuItem("(nothing selected)", "", false, false); ui.EndPopup(); return; }
    ui.MenuHeading("COMMON");
    if (ui.MenuItem("Static Mesh", "", false, !e.Has<MeshRendererComponent>())) {
        RecordUndo();
        auto& mr = e.Add<MeshRendererComponent>();
        mr.MeshName = "Cube";
        mr.MeshAsset = s.GetAssets().GetMesh("Cube");
        mr.MaterialAsset = Material::Create(e.GetName(), {1, 1, 1, 1}, 0.5f);
        mr.Tint = {0.64f, 0.66f, 0.7f, 1.0f};
    }
    if (ui.MenuItem("Collision", "", false, !e.Has<ColliderComponent>())) {
        RecordUndo();
        auto& c = e.Add<ColliderComponent>();
        if (auto* mr = e.TryGet<MeshRendererComponent>(); mr && mr->MeshName == "Sphere") c.Shape = ColliderShape::Sphere;
    }
    if (ui.MenuItem("Physics (Rigid Body)", "", false, !e.Has<RigidBodyComponent>())) {
        RecordUndo();
        e.Add<RigidBodyComponent>();
        if (!e.Has<ColliderComponent>()) e.Add<ColliderComponent>();
    }
    if (ui.MenuItem("Light", "", false, !e.Has<LightComponent>())) { RecordUndo(); e.Add<LightComponent>(); }
    if (ui.MenuItem("Camera", "", false, !e.Has<CameraComponent>())) { RecordUndo(); e.Add<CameraComponent>().Primary = !s.GetPrimaryCameraEntity(); }
    ui.MenuHeading("SCRIPTING");
    const bool canScript = !e.Has<LuauScriptComponent>() && !m_Project.Directory.empty();
    if (ui.BeginMenu("Existing Script", canScript)) {
        RefreshProjectFiles();
        if (m_ScriptFiles.empty()) ui.MenuItem("(no scripts in Scripts/)", "", false, false);
        for (const auto& path : m_ScriptFiles)
            if (ui.MenuItem(path)) { RecordUndo(); e.Add<LuauScriptComponent>().ScriptPath = path; }
        ui.EndMenu();
    }
    if (ui.MenuItem("New Luau Script", "", false, canScript)) NewScript(false);
    if (ui.MenuItem("New Python Script", "", false, canScript)) NewScript(true);
    ui.EndPopup();
}

void EditorApp::DrawColorPalette(UIContext& ui) {
    if (!m_PaletteTarget) return;
    Entity e = GetScene()->GetEntity(m_PaletteEntity);
    if (!e || m_Playing) { m_PaletteTarget = 0; return; }
    UIRenderer& r = ui.Renderer();
    const int cols = 6;
    const int count = (int)std::size(kPalette);
    const float cell = 26.0f, gap = 4.0f;
    const float w = cols * (cell + gap) + gap + 4, h = static_cast<float>((count + cols - 1) / cols) * (cell + gap) + gap + 28;   // whole rows
    const float x = std::min(m_PaletteAnchor.x, ui.Width() - w - 4);
    const float y = std::min(m_PaletteAnchor.y + 2, ui.Height() - h - 4);
    ui.BeginOverlay(x, y, w, h);
    r.Text(x + 8, y + 6, "Pick a color", ui.Style.TextDim, 0.92f);
    bool picked = false;
    for (int i = 0; i < count; ++i) {
        const float cx = x + gap + 2 + (i % cols) * (cell + gap), cy = y + 26 + static_cast<float>(i / cols) * (cell + gap);
        const Vec3& c = kPalette[i];
        const bool hov = ui.IsHovered(cx, cy, cell, cell);
        r.Rect(cx, cy, cell, cell, {c.x, c.y, c.z, 1}, 3);
        if (hov) r.RectOutline(cx - 1, cy - 1, cell + 2, cell + 2, ui.Style.TextBright, 2, 4);
        if (hov && ui.MousePressed()) {
            RecordUndo();
            if (m_PaletteTarget == 1) { if (auto* mr = e.TryGet<MeshRendererComponent>()) mr->Tint = {c.x, c.y, c.z, mr->Tint.w}; }
            else if (auto* l = e.TryGet<LightComponent>()) l->Color = c;
            picked = true;
        }
    }
    ui.EndOverlay();
    const Vec2 m = ui.MousePos();
    const bool inside = m.x >= x && m.y >= y && m.x < x + w && m.y < y + h;
    if (picked || (ui.MousePressed() && !inside) || Input::WasKeyPressed(Key::Escape)) m_PaletteTarget = 0;
}

// =============================================================================
// Place Actors
// =============================================================================
void EditorApp::RunToolAction(ToolAction action) {
    switch (action) {
        case ToolAction::Part: SpawnPrimitive("Cube", false); break;
        case ToolAction::Sphere: SpawnPrimitive("Sphere", false); break;
        case ToolAction::Plane: SpawnPrimitive("Plane", false, "Plane"); break;
        case ToolAction::Crate: SpawnPrimitive("Cube", true); break;
        case ToolAction::Ball: SpawnPrimitive("Sphere", true); break;
        case ToolAction::Empty: SpawnEmpty("Folder"); break;
        case ToolAction::PointLight: SpawnLight(false); break;
        case ToolAction::Sun: SpawnLight(true); break;
        case ToolAction::Camera: SpawnCamera(); break;
        case ToolAction::SpawnPoint:
            if (Entity e = SpawnPrimitive("Cube", false, "SpawnPoint")) {
                e.Transform().Scale = {4, 0.4f, 4};
                e.Get<MeshRendererComponent>().Tint = {0.4f, 0.42f, 0.46f, 1};
                e.Add<ColliderComponent>();
            }
            break;
        case ToolAction::Trigger:
            if (Entity e = SpawnEmpty("Trigger")) {
                auto& c = e.Add<ColliderComponent>();
                c.IsTrigger = true;
                c.HalfExtents = Vec3(2.0f);
            }
            break;
        case ToolAction::Script:
            SpawnEmpty("ScriptObject");
            NewScript(false);
            break;
        case ToolAction::Count: break;
    }
    // Recently placed (newest first, unique, at most 8).
    if (action == ToolAction::Count) return;
    m_RecentActions.erase(std::remove(m_RecentActions.begin(), m_RecentActions.end(), (u8)action), m_RecentActions.end());
    m_RecentActions.insert(m_RecentActions.begin(), (u8)action);
    if (m_RecentActions.size() > 8) m_RecentActions.resize(8);
}

void EditorApp::DrawToolbox(UIContext& ui, float x, float y, float w, float h) {
    bool open = true;
    ui.BeginDock("Place Actors", Icon::PlaceActors, x, y, w, h, &open);
    if (!open) { m_Settings.ShowToolbox = false; m_Settings.Save(); }
    UIRenderer& r = ui.Renderer();
    const UIStyle& st = ui.Style;
    const bool edit = !m_Playing;
    float cy = y + DockHeader + 6;
    ui.SearchBox("toolbox_filter", m_ToolboxFilter, x + 8, cy, w - 16, 24, "Search Classes");
    cy += 32;
    const bool searching = !m_ToolboxFilter.empty();

    // ---- categories (left column) ----
    const float catW = searching ? 0.0f : Clamp(std::floor(w * 0.4f), 96.0f, 112.0f);
    const float bodyY = cy, bodyH = std::max(0.0f, y + h - cy);
    if (!searching) {
        r.Rect(x, bodyY, catW, bodyH, st.PanelAlt);
        const float ch = 34.0f;
        for (int i = 0; i < (int)std::size(kCategories); ++i) {
            const float ry = bodyY + 4 + i * ch;
            if (ry + ch > bodyY + bodyH) break;
            const bool active = m_PlaceCategory == i;
            const bool hov = ui.IsHovered(x, ry, catW, ch);
            if (active) { r.Rect(x, ry, catW, ch, st.Button); r.Rect(x, ry, 3, ch, st.Primary); }
            else if (hov) r.Rect(x, ry, catW, ch, st.HoverFill);
            r.IconImage(kCategories[i].Ic, x + 10, ry + (ch - 16) * 0.5f, 16, active || hov ? st.TextBright : st.Text);
            TextFit(r, x + 32, ry + (ch - r.LineHeight(0.95f)) * 0.5f, kCategories[i].Name, active || hov ? st.TextBright : st.Text, catW - 36, 0.95f);
            if (hov && ui.MousePressed()) { m_PlaceCategory = i; m_ToolboxScroll = 0.0f; }
        }
    }

    // ---- items (right column) ----
    const float lx = x + catW, lw = w - catW;
    if (ui.IsHovered(lx, bodyY, lw, bodyH)) m_ToolboxScroll -= Input::GetScrollDelta() * 40.0f;
    r.PushClip(lx, bodyY, lw, bodyH);
    float iy = bodyY + 4 - m_ToolboxScroll;
    const float itemH = 40.0f;
    auto item = [&](Icon icon, std::string_view label, bool colored) {
        const float ry = iy;
        iy += itemH;
        if (ry + itemH < bodyY || ry > bodyY + bodyH) return false;
        const bool hov = edit && ui.IsHovered(lx + 4, ry, lw - 8, itemH - 2);
        if (hov) r.Rect(lx + 4, ry, lw - 8, itemH - 2, ui.MouseDown() ? st.Field : st.Button, st.Rounding);
        r.Rect(lx + 9, ry + 3, itemH - 8, itemH - 8, st.Field, 3);
        r.IconImage(icon, lx + 9 + (itemH - 8 - 20) * 0.5f, ry + 3 + (itemH - 8 - 20) * 0.5f, 20,
                    colored ? Vec4(1.0f) : edit ? (hov ? st.TextBright : st.Text) : st.TextDisabled);
        TextFit(r, lx + itemH + 8, ry + (itemH - 2 - r.LineHeight()) * 0.5f, label, edit ? (hov ? st.TextBright : st.Text) : st.TextDisabled, lw - itemH - 16);
        if (hov) ui.BlockMouse(lx, ry, lw, itemH);
        return hov && ui.MousePressed();
    };
    RefreshProjectFiles();
    const int category = searching ? 7 : m_PlaceCategory;
    if (category == 0 && !searching) {
        if (m_RecentActions.empty()) {
            r.Text(lx + 10, iy + 8, "Nothing placed yet.", st.TextDim, 0.92f);
            iy += 30;
        }
        for (u8 a : m_RecentActions) {
            const ToolItem& t = Tool((ToolAction)a);
            if (item(t.Ic, t.Label, false)) RunToolAction(t.Action);
        }
    } else {
        if (category != 6) {
            for (const ToolItem& t : kTools) {
                if (!InCategory(t.Action, category) || !ContainsNoCase(t.Label, m_ToolboxFilter)) continue;
                if (item(t.Ic, t.Label, false)) RunToolAction(t.Action);
            }
        }
        if (category == 6 || category == 7) {
            for (size_t i = 0; i < m_ModelFiles.size(); ++i) {
                if (!ContainsNoCase(m_ModelNames[i], m_ToolboxFilter)) continue;
                if (item(m_ModelIcons[i], m_ModelNames[i], false)) {
                    if (Entity e = SpawnPrimitive(m_ModelFiles[i], false, m_ModelNames[i])) {
                        e.Get<MeshRendererComponent>().Tint = Vec4(1.0f);
                        e.Transform().Scale = Vec3(1.0f);
                    }
                }
            }
            if (category == 6 && !searching) {
                if (m_ModelFiles.empty()) {
                    r.Text(lx + 10, iy + 6, "No models in this project yet.", st.TextDim, 0.92f);
                    r.Text(lx + 10, iy + 24, "Import .glb / .gltf / .obj files:", st.TextDim, 0.92f);
                    iy += 48;
                }
                if (item(Icon::ImportArrow, "Import 3D Model...", false) && !m_Project.Directory.empty()) ImportModel();
            }
        }
    }
    const float contentH = iy + m_ToolboxScroll - bodyY + 6;
    r.PopClip();
    ui.Scrollbar("toolbox_scroll", x + w - 9, bodyY, bodyH, contentH, m_ToolboxScroll);
    ui.EndDock();
}

// =============================================================================
// bottom panel: Content Browser | Output Log
// =============================================================================
void EditorApp::DrawBottomPanel(UIContext& ui, float x, float y, float w, float h) {
    static constexpr Icon icons[] = {Icon::BrowseFolder, Icon::OutputLog};
    static constexpr const char* titles[] = {"Content Browser", "Output Log"};
    bool open = true;
    int tab = Clamp(m_Settings.BottomTab, 0, 1);
    ui.BeginDockTabs(icons, titles, 2, tab, x, y, w, h, &open);
    if (tab != m_Settings.BottomTab) { m_Settings.BottomTab = tab; m_Settings.Save(); }
    if (!open) { m_Settings.ShowOutput = false; m_Settings.Save(); }
    if (tab == 0) DrawContentBrowser(ui, x, y + DockHeader, w, h - DockHeader);
    else DrawOutput(ui, x, y + DockHeader, w, h - DockHeader);
    ui.EndDock();
}

void EditorApp::ActivateContentItem(size_t index) {
    if (index >= m_ContentItems.size()) return;
    const ContentItem& item = m_ContentItems[index];
    if (item.Ic == Icon::Level) {
        if (m_Dirty) SaveScene();
        OpenLevel(item.Path);
    } else if (item.Ic == Icon::ScriptMono || item.Ic == Icon::PythonMono) {
        OpenScript(item.Path);
    } else if (item.Ic == Icon::MeshMono) {
        if (Entity e = SpawnPrimitive(item.Path, false, item.Name)) {
            e.Get<MeshRendererComponent>().Tint = Vec4(1.0f);
            e.Transform().Scale = Vec3(1.0f);
        }
    } else if (item.Ic == Icon::WorldMono) {
        Entity e = GetScene()->GetEntity(m_Selected);
        auto* mr = e ? e.TryGet<MeshRendererComponent>() : nullptr;
        if (!mr || m_Playing) { m_Status = "Select an object with a mesh to apply the texture " + item.Name; return; }
        RecordUndo();
        mr->MaterialAsset = mr->MaterialAsset ? CreateRef<Material>(*mr->MaterialAsset) : CreateRef<Material>();
        mr->MaterialAsset->AlbedoMap = GetScene()->GetAssets().GetTexture(item.Path);
        m_Status = "Applied " + item.Name + " to " + e.GetName();
    }
}

void EditorApp::DrawContentBrowser(UIContext& ui, float x, float y, float w, float h) {
    UIRenderer& r = ui.Renderer();
    const UIStyle& st = ui.Style;
    const bool hasProject = !m_Project.Directory.empty();
    RefreshProjectFiles();

    // ---- toolbar: Add, Import, Save All, path ----
    const float tbH = 36.0f;
    float bx = x + 6;
    const float by = y + 5, bh = tbH - 10;
    {
        const float addX = bx;
        const float aw = 10 + 14 + 6 + r.TextWidth("Add") + 15 + 8;
        const bool hov = hasProject && ui.IsHovered(bx, by, aw, bh);
        r.Rect(bx, by, aw, bh, hov ? st.Hover : st.Button, st.Rounding);
        r.IconImage(Icon::AddGreen, bx + 10, by + (bh - 14) * 0.5f, 14, hasProject ? Vec4(1.0f) : st.TextDisabled);
        r.Text(bx + 30, by + (bh - r.LineHeight()) * 0.5f, "Add", hasProject ? (hov ? st.TextBright : st.Text) : st.TextDisabled);
        r.IconImage(Icon::CaretDown, bx + aw - 16, by + (bh - 9) * 0.5f, 9, st.Text);
        if (hov && ui.MousePressed()) ui.OpenPopup("cb_add", addX, by + bh + 2);
        bx += aw + 4;
    }
    if (ToolbarButton(ui, bx, by, bh, Icon::ImportArrow, "Import", false, "Import a 3D model (.glb / .gltf / .obj)", hasProject && !m_Playing)) ImportModel();
    if (ToolbarButton(ui, bx, by, bh, Icon::SaveAll, "Save All", false, "Save the level (Ctrl+S)", hasProject && !m_Playing)) SaveScene();
    r.Rect(bx + 4, by + 4, 1, bh - 8, st.Separator);
    bx += 12;
    // Path breadcrumb.
    {
        const bool hovRoot = ui.IsHovered(bx, by, r.TextWidth("Content") + 8, bh);
        r.IconImage(Icon::FolderColor, bx, by + (bh - 16) * 0.5f, 16);
        bx += 20;
        r.Text(bx, by + (bh - r.LineHeight()) * 0.5f, "Content", hovRoot || m_ContentFolder.empty() ? st.TextBright : st.Text);
        if (hovRoot && ui.MousePressed()) m_ContentFolder.clear();
        bx += r.TextWidth("Content") + 6;
        if (!m_ContentFolder.empty()) {
            r.IconImage(Icon::CaretRight, bx, by + (bh - 8) * 0.5f, 8, st.TextDim);
            bx += 14;
            r.Text(bx, by + (bh - r.LineHeight()) * 0.5f, m_ContentFolder, st.TextBright);
        }
    }
    const float searchW = std::min(260.0f, w * 0.3f);
    ui.SearchBox("content_filter", m_ContentFilter, x + w - searchW - 10, by + 1, searchW, bh - 2, "Search Content");
    const float bodyY = y + tbH;
    const float footerH = 22.0f;
    const float bodyH = std::max(0.0f, y + h - bodyY - footerH);
    r.Rect(x, bodyY - 1, w, 1, st.Background);

    // ---- sources (folder tree) ----
    const float srcW = std::min(190.0f, std::floor(w * 0.22f));
    r.Rect(x, bodyY, srcW, bodyH, st.PanelAlt);
    r.Rect(x + srcW, bodyY, 1, bodyH, st.Background);
    {
        float fy = bodyY + 6;
        auto folderRow = [&](const std::string& label, const std::string& folder, int depth) {
            const float rowH = 22.0f;
            if (fy + rowH > bodyY + bodyH) return;
            const bool active = m_ContentFolder == folder;
            const bool hov = ui.IsHovered(x, fy, srcW, rowH);
            if (active) r.Rect(x, fy, srcW, rowH, st.Selection);
            else if (hov) r.Rect(x, fy, srcW, rowH, st.HoverFill);
            const float ix = x + 10 + depth * 14.0f;
            if (depth == 0) r.IconImage(Icon::CaretDown, ix, fy + (rowH - 8) * 0.5f, 8, st.Text);
            r.IconImage(Icon::FolderColor, ix + 12, fy + (rowH - 15) * 0.5f, 15);
            TextFit(r, ix + 32, fy + (rowH - r.LineHeight()) * 0.5f, label, active || hov ? st.TextBright : st.Text, srcW - (ix + 36 - x));
            if (hov && ui.MousePressed()) { m_ContentFolder = folder; m_ContentScroll = 0.0f; }
            fy += rowH;
        };
        folderRow(hasProject ? "Content" : "(no project)", "", 0);
        for (const std::string& f : m_ContentFolders) folderRow(f, f, 1);
    }

    // ---- asset tiles ----
    const float gx = x + srcW + 1, gw = w - srcW - 1;
    m_ContentShown.clear();
    for (u32 i = 0; i < (u32)m_ContentItems.size(); ++i) {
        const ContentItem& it = m_ContentItems[i];
        if (!m_ContentFolder.empty() && fs::path(it.Path).parent_path().generic_string() != m_ContentFolder) continue;
        if (!ContainsNoCase(it.Name, m_ContentFilter)) continue;
        m_ContentShown.push_back(i);
    }
    const float tileW = 88.0f, thumbH = 64.0f, tileH = thumbH + 42.0f, gap = 8.0f;
    const int cols = std::max(1, (int)((gw - gap) / (tileW + gap)));
    const int rowsN = ((int)m_ContentShown.size() + cols - 1) / cols;
    const float contentH = gap + rowsN * (tileH + gap);
    if (ui.IsHovered(gx, bodyY, gw, bodyH)) m_ContentScroll -= Input::GetScrollDelta() * 60.0f;
    m_ContentScroll = Clamp(m_ContentScroll, 0.0f, std::max(0.0f, contentH - bodyH));
    r.PushClip(gx, bodyY, gw, bodyH);
    if (m_ContentShown.empty()) {
        const char* msg = !hasProject ? "Open a project to browse its content." : !m_ContentFilter.empty() ? "No items match the search." : "This folder is empty.";
        r.Text(gx + (gw - r.TextWidth(msg)) * 0.5f, bodyY + 30, msg, st.TextDim);
    }
    for (size_t k = 0; k < m_ContentShown.size(); ++k) {
        const u32 i = m_ContentShown[k];
        const ContentItem& it = m_ContentItems[i];
        const float tx = gx + gap + static_cast<float>(k % cols) * (tileW + gap);
        const float ty = bodyY + gap + static_cast<float>(k / cols) * (tileH + gap) - m_ContentScroll;
        if (ty + tileH < bodyY || ty > bodyY + bodyH) continue;
        const bool selected = m_ContentSelected == (int)i;
        const bool hov = ui.IsHovered(tx, ty, tileW, tileH);
        // Card: thumbnail area, type color bar, name and type.
        r.Shadow(tx + 1, ty + 2, tileW, tileH, 4, 5, {0, 0, 0, 0.35f});
        r.Rect(tx, ty, tileW, tileH, hov ? st.Button : st.PanelHeader, 4);
        r.Rect(tx, ty, tileW, thumbH, ColorHex(0x1C1C1C), 4);
        r.Rect(tx, ty + thumbH - 4, tileW, 4, ColorHex(0x1C1C1C));
        const float iconS = 38.0f;
        r.IconImage(it.Ic, tx + (tileW - iconS) * 0.5f, ty + (thumbH - iconS) * 0.5f, iconS, it.Ic == Icon::Level ? Vec4(1.0f) : st.Text);
        r.Rect(tx, ty + thumbH, tileW, 2, it.TypeColor);
        TextFit(r, tx + 6, ty + thumbH + 6, it.Name, selected || hov ? st.TextBright : st.Text, tileW - 12, 0.92f);
        TextFit(r, tx + 6, ty + thumbH + 23, it.Type, st.TextDim, tileW - 12, 0.8f);
        if (selected) r.RectOutline(tx, ty, tileW, tileH, st.Primary, 2, 4);
        if (hov) {
            ui.ShowTooltip(it.Path);
            if (ui.MousePressed()) {
                m_ContentSelected = (int)i;
                if (ui.IsDoubleClicked(tx, ty, tileW, tileH)) ActivateContentItem(i);
            }
            if (ui.IsRightClicked(tx, ty, tileW, tileH)) {
                m_ContentSelected = (int)i;
                ui.OpenPopup("cb_item");
            }
        }
    }
    r.PopClip();
    ui.Scrollbar("content_scroll", x + w - 9, bodyY, bodyH, contentH, m_ContentScroll);

    // ---- footer ----
    const float fy = y + h - footerH;
    r.Rect(x, fy, w, footerH, st.PanelHeader);
    const std::string footer = Format("{} items{}", m_ContentShown.size(), m_ContentSelected >= 0 ? " (1 selected)" : "");
    r.Text(x + 10, fy + (footerH - r.LineHeight(0.92f)) * 0.5f, footer, st.Text, 0.92f);
    const char* hint = "Double-click: open / place";
    r.Text(x + w - r.TextWidth(hint, 0.92f) - 12, fy + (footerH - r.LineHeight(0.92f)) * 0.5f, hint, st.TextDim, 0.92f);

}

// =============================================================================
// Output Log
// =============================================================================
void EditorApp::DrawOutput(UIContext& ui, float x, float y, float w, float h) {
    UIRenderer& r = ui.Renderer();
    const UIStyle& st = ui.Style;

    // ---- toolbar: filter, search, clear ----
    const float tbH = 34.0f, by = y + 5, bh = tbH - 10;
    float bx = x + 6;
    {
        const float fx = bx;
        if (ToolbarButton(ui, bx, by, bh, Icon::Filter, "Filters", true, "Show only problems", true, m_OutputErrorsOnly))
            ui.OpenPopup("out_filter", fx, by + bh + 2);
    }
    const float searchW = std::min(320.0f, w * 0.4f);
    ui.SearchBox("output_filter", m_OutputFilter, bx + 4, by + 1, searchW, bh - 2, "Search Log");
    bx += searchW + 10;
    if (ToolbarButton(ui, bx, by, bh, Icon::TrashMono, "Clear", false, "Clear the log")) {
        std::lock_guard<std::mutex> lock(m_LogMutex);
        m_Log.clear();
        m_LogWarnings = m_LogErrors = 0;
    }

    const float listY = y + tbH, listH = std::max(0.0f, y + h - listY);
    const float lineH = r.LineHeight(0.92f, Font::Code) + 3;
    // Copy only the lines on screen (log lines can arrive from worker threads,
    // so the lock is held briefly; the scratch vectors keep their capacity).
    size_t total = 0;
    {
        std::lock_guard<std::mutex> lock(m_LogMutex);
        m_OutputIndex.clear();
        const bool filtered = m_OutputErrorsOnly || !m_OutputFilter.empty();
        if (filtered) {
            for (u32 i = 0; i < (u32)m_Log.size(); ++i) {
                if (m_OutputErrorsOnly && m_Log[i].Level < LogLevel::Warn) continue;
                if (!ContainsNoCase(m_Log[i].Text, m_OutputFilter)) continue;
                m_OutputIndex.push_back(i);
            }
            total = m_OutputIndex.size();
        } else {
            total = m_Log.size();
        }
        const float content = total * lineH + 8;
        const float maxScroll = std::max(0.0f, content - listH);
        if (ui.IsHovered(x, listY, w, listH)) {
            const float wheel = Input::GetScrollDelta();
            if (wheel != 0.0f) { m_OutputScroll -= wheel * lineH * 3; m_OutputFollow = false; }
        }
        if (m_OutputFollow) m_OutputScroll = maxScroll;
        m_OutputScroll = Clamp(m_OutputScroll, 0.0f, maxScroll);
        if (m_OutputScroll >= maxScroll - 1.0f) m_OutputFollow = true;
        m_OutputFirst = std::max(0, (int)(m_OutputScroll / lineH));
        const int last = std::min((int)total, m_OutputFirst + (int)(listH / lineH) + 2);
        const size_t count = (size_t)std::max(0, last - m_OutputFirst);
        if (m_OutputVisible.size() < count) m_OutputVisible.resize(count);
        for (size_t k = 0; k < count; ++k) {
            const LogLine& src = m_Log[filtered ? m_OutputIndex[m_OutputFirst + k] : (size_t)m_OutputFirst + k];
            m_OutputVisible[k].Level = src.Level;
            m_OutputVisible[k].Text.assign(src.Text);   // reuses the string's buffer
        }
        m_OutputVisibleCount = count;
    }

    r.Rect(x, listY, w, listH, st.Background);
    r.PushClip(x, listY, w, listH);
    for (size_t k = 0; k < m_OutputVisibleCount; ++k) {
        const LogLine& l = m_OutputVisible[k];
        const float ly = listY + 4 + (m_OutputFirst + (int)k) * lineH - m_OutputScroll;
        Vec4 color = st.Text;
        if (l.Level == LogLevel::Warn) color = ColorHex(0xFFC83D);
        else if (l.Level >= LogLevel::Error) color = ColorHex(0xFF6464);
        else if (l.Level == LogLevel::Trace) color = st.TextDim;
        else if (l.Text.compare(0, 2, "> ") == 0) color = st.Accent;
        r.Text(x + 10, ly, l.Text, color, 0.92f, Font::Code);
    }
    r.PopClip();
    float scroll = m_OutputScroll;
    ui.Scrollbar("output_scroll", x + w - 9, listY, listH, total * lineH + 8, scroll);
    if (scroll != m_OutputScroll) { m_OutputScroll = scroll; m_OutputFollow = false; }
}

void EditorApp::DrawPanelPopups(UIContext& ui) {
    const bool hasProject = !m_Project.Directory.empty();
    if (ui.BeginPopup("cb_add", 240.0f)) {
        ui.MenuHeading("CREATE");
        if (ui.MenuItem("New Luau Script", "", false, hasProject)) NewScript(false);
        if (ui.MenuItem("New Python Script", "", false, hasProject)) NewScript(true);
        ui.MenuHeading("IMPORT");
        if (ui.MenuItem("Import 3D Model...", "", false, hasProject && !m_Playing)) ImportModel();
        if (ui.MenuItem("Show Project Folder", "", false, hasProject)) LapisApp::OpenInShell(m_Project.Directory);
        ui.EndPopup();
    }
    if (ui.BeginPopup("cb_item", 230.0f)) {
        const bool valid = m_ContentSelected >= 0 && m_ContentSelected < (int)m_ContentItems.size();
        if (ui.MenuItem("Open / Place", "", false, valid)) ActivateContentItem((size_t)m_ContentSelected);
        if (ui.MenuItem("Show in Folder", "", false, valid))
            LapisApp::OpenInShell(fs::path(m_Project.Path(m_ContentItems[(size_t)m_ContentSelected].Path)).parent_path().string());
        if (valid && m_ContentItems[(size_t)m_ContentSelected].Ic != Icon::MeshMono && ui.MenuItem("Open in VS Code"))
            LapisApp::OpenInVSCode(m_Project.Path(m_ContentItems[(size_t)m_ContentSelected].Path));
        ui.EndPopup();
    }
    if (ui.BeginPopup("out_filter", 220.0f)) {
        ui.MenuHeading("VERBOSITY");
        if (ui.MenuItem("All Messages", "", !m_OutputErrorsOnly)) m_OutputErrorsOnly = false;
        if (ui.MenuItem("Warnings and Errors", "", m_OutputErrorsOnly)) m_OutputErrorsOnly = true;
        ui.EndPopup();
    }
}

void EditorApp::RunCommand(const std::string& command) {
    LAPIS_INFO("> {}", command);
    m_OutputFollow = true;
    ScriptEngine& se = GetScene()->GetScripts();
    if (!se.RunString(command, "=command")) LAPIS_WARN("The command failed (see the error above)");
}

} // namespace LapisEditor
