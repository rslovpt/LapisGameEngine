// Lapis Editor - docked panels: Explorer (scene tree), Properties (component
// grid), Toolbox (insertable objects + project models), Output (log +
// command bar), plus their context menus and the color palette.

#include "EditorApp.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <functional>

#include "Lapis/Scripting/Python/PythonScripting.h"

namespace LapisEditor {

namespace {
    constexpr float RowH = 22.0f;
    constexpr float DockHeader = 26.0f;

    // Case-insensitive substring test without allocating.
    bool ContainsNoCase(std::string_view text, std::string_view needle) {
        if (needle.empty()) return true;
        const auto it = std::search(text.begin(), text.end(), needle.begin(), needle.end(), [](char a, char b) {
            return std::tolower((unsigned char)a) == std::tolower((unsigned char)b);
        });
        return it != text.end();
    }

    Icon ModelIcon(std::string_view name) {
        auto has = [&](std::string_view word) { return ContainsNoCase(name, word); };
        if (has("tree") || has("bush") || has("grass")) return Icon::Tree;
        if (has("house") || has("hut") || has("cabin")) return Icon::House;
        if (has("rock") || has("stone")) return Icon::Terrain;
        if (has("crate") || has("barrel") || has("box")) return Icon::Crate;
        return Icon::Model;
    }

    // Roblox-style quick colors (sRGB 0..1).
    const Vec3 kPalette[] = {
        {0.95f, 0.95f, 0.95f}, {0.78f, 0.78f, 0.8f}, {0.64f, 0.66f, 0.7f}, {0.39f, 0.4f, 0.43f}, {0.2f, 0.2f, 0.22f}, {0.07f, 0.07f, 0.08f},
        {0.77f, 0.16f, 0.11f}, {1.0f, 0.35f, 0.35f}, {0.85f, 0.52f, 0.25f}, {1.0f, 0.69f, 0.0f}, {0.96f, 0.8f, 0.19f}, {1.0f, 0.95f, 0.6f},
        {0.29f, 0.59f, 0.29f}, {0.16f, 0.5f, 0.28f}, {0.64f, 0.85f, 0.38f}, {0.14f, 0.65f, 0.6f}, {0.35f, 0.83f, 0.85f}, {0.59f, 0.78f, 0.93f},
        {0.05f, 0.41f, 0.67f}, {0.13f, 0.33f, 0.86f}, {0.2f, 0.18f, 0.55f}, {0.42f, 0.2f, 0.62f}, {0.71f, 0.5f, 0.86f}, {1.0f, 0.6f, 0.8f},
        {0.49f, 0.36f, 0.27f}, {0.63f, 0.37f, 0.21f}, {0.8f, 0.56f, 0.41f}, {0.84f, 0.77f, 0.6f}, {0.5f, 0.56f, 0.4f}, {0.34f, 0.42f, 0.25f},
    };
}

Icon EditorApp::EntityIcon(Entity e) const {
    if (e.Has<CameraComponent>()) return Icon::Camera;
    if (auto* l = e.TryGet<LightComponent>()) return l->Type == LightType::Directional ? Icon::Sun : Icon::Light;
    if (auto* sc = e.TryGet<LuauScriptComponent>(); sc && !e.Has<MeshRendererComponent>())
        return Python::IsPythonScript(sc->ScriptPath) ? Icon::PythonScript : Icon::Script;
    if (auto* mr = e.TryGet<MeshRendererComponent>()) {
        if (e.Has<RigidBodyComponent>() && e.Get<RigidBodyComponent>().Type == BodyType::Dynamic) return mr->MeshName == "Sphere" ? Icon::Ball : Icon::Crate;
        if (mr->MeshName == "Sphere") return Icon::Sphere;
        if (mr->MeshName == "Cube" || mr->MeshName == "Plane") return Icon::Part;
        return Icon::Model;
    }
    if (e.Has<ColliderComponent>()) return Icon::Collider;
    return Icon::Folder;
}

std::string EditorApp::EntityType(Entity e) const {
    if (e.Has<CameraComponent>()) return "Camera";
    if (auto* l = e.TryGet<LightComponent>()) return l->Type == LightType::Directional ? "Sun light" : "Point light";
    if (auto* mr = e.TryGet<MeshRendererComponent>()) {
        if (e.Has<RigidBodyComponent>()) return "Physics part";
        if (mr->MeshName == "Cube" || mr->MeshName == "Sphere" || mr->MeshName == "Plane") return "Part";
        return "Model";
    }
    if (e.Has<LuauScriptComponent>()) return "Script object";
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
        m_ModelIcons.push_back(ModelIcon(m_ModelNames.back()));
    }
    m_TextureFiles = ProjectFiles("Textures", {".tga", ".bmp", ".png", ".jpg"});
    m_MeshOptions = {"Cube", "Sphere", "Plane"};
    m_MeshOptions.insert(m_MeshOptions.end(), m_ModelFiles.begin(), m_ModelFiles.end());
    m_TextureOptions = {"None", "Checker", "White"};
    m_TextureOptions.insert(m_TextureOptions.end(), m_TextureFiles.begin(), m_TextureFiles.end());
    m_SceneFiles = ProjectFiles("Scenes", {".scene"});
    m_ScriptFiles = ProjectFiles("Scripts", {".luau", ".py"});
}

// =============================================================================
// Explorer
// =============================================================================
void EditorApp::DrawExplorer(UIContext& ui, float x, float y, float w, float h) {
    bool open = true;
    ui.BeginDock("Explorer", Icon::Explorer, x, y, w, h, &open);
    if (!open) { m_Settings.ShowExplorer = false; m_Settings.Save(); }
    UIRenderer& r = ui.Renderer();
    Scene& scene = *GetScene();
    Registry& reg = scene.GetRegistry();

    float cy = y + DockHeader + 6;
    ui.InputText("explorer_filter", m_ExplorerFilter, x + 6, cy, w - 12, 24, "Filter workspace", UIContext::InputLive);
    if (m_ExplorerFilter.empty()) r.IconImage(Icon::Search, x + w - 28, cy + 4, 16, {1, 1, 1, 0.6f});
    cy += 30;
    const float listY = cy, listH = std::max(0.0f, y + h - cy - 2);

    // Rows: Workspace, the entity tree, Lighting. Built into reused member
    // vectors every frame (no allocations once warm).
    auto& rows = m_ExplorerRows;
    rows.clear();
    rows.push_back({{}, 0, true, ExplorerRow::Workspace});
    if (!m_ExplorerFilter.empty()) {
        reg.EachEntity([&](EntityID id) {
            if (ContainsNoCase(reg.Get<NameComponent>(id).Name, m_ExplorerFilter)) rows.push_back({id, 1, false, ExplorerRow::Object});
        });
    } else if (!m_Collapsed.count(0xFFFFFFFFu)) {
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
    rows.push_back({{}, 0, false, ExplorerRow::Lighting});

    // Scroll
    const float content = rows.size() * RowH + 4;
    const float maxScroll = std::max(0.0f, content - listH);
    if (ui.IsHovered(x, listY, w, listH)) m_ExplorerScroll -= Input::GetScrollDelta() * RowH * 3;
    m_ExplorerScroll = Clamp(m_ExplorerScroll, 0.0f, maxScroll);
    // Keep the selection visible when it changes from the viewport.
    if (m_Selected != m_ExplorerLastSelected && m_Selected) {
        for (size_t i = 0; i < rows.size(); ++i) {
            if (rows[i].Kind != ExplorerRow::Object || rows[i].Id != m_Selected) continue;
            const float top = i * RowH;
            if (top < m_ExplorerScroll) m_ExplorerScroll = top;
            if (top + RowH > m_ExplorerScroll + listH) m_ExplorerScroll = top + RowH - listH;
        }
    }
    m_ExplorerLastSelected = m_Selected;

    r.PushClip(x, listY, w, listH);
    const Vec2 mouse = ui.MousePos();
    const int first = std::max(0, (int)(m_ExplorerScroll / RowH));
    const int last = std::min((int)rows.size(), first + (int)(listH / RowH) + 2);
    int dropRow = -1;
    for (int i = first; i < last; ++i) {
        const ExplorerRow& row = rows[i];
        const float ry = listY + 2 + i * RowH - m_ExplorerScroll;
        const float indent = 22.0f + row.Depth * 16.0f;
        const bool hovered = ui.IsHovered(x, ry, w, RowH);
        Entity e = row.Kind == ExplorerRow::Object ? scene.GetEntity(row.Id) : Entity();
        const bool selected = (row.Kind == ExplorerRow::Object && row.Id == m_Selected) || (row.Kind == ExplorerRow::Lighting && m_LightingSelected);
        if (i % 2 == 1) r.Rect(x, ry, w, RowH, {1, 1, 1, 0.015f});
        if (selected) r.Rect(x + 2, ry, w - 4, RowH, ui.Style.Selection, 3);
        else if (hovered) r.Rect(x + 2, ry, w - 4, RowH, ui.Style.HoverFill, 3);

        // expand arrow
        if (row.HasChildren && m_ExplorerFilter.empty()) {
            const u32 key = row.Kind == ExplorerRow::Workspace ? 0xFFFFFFFFu : row.Id.Index;
            const bool collapsed = m_Collapsed.count(key) > 0;
            r.IconImage(collapsed ? Icon::ArrowRight : Icon::ArrowDown, x + indent - 14, ry + 5, 12);
            if (ui.IsClicked(x + indent - 16, ry, 16, RowH)) {
                if (collapsed) m_Collapsed.erase(key); else m_Collapsed.insert(key);
                continue;
            }
        }
        const Icon icon = row.Kind == ExplorerRow::Workspace ? Icon::Workspace : row.Kind == ExplorerRow::Lighting ? Icon::Sun : EntityIcon(e);
        r.IconImage(icon, x + indent, ry + 3, 16);
        const float tx = x + indent + 22;
        const std::string_view name = row.Kind == ExplorerRow::Workspace ? std::string_view("Workspace")
                                    : row.Kind == ExplorerRow::Lighting ? std::string_view("Lighting") : std::string_view(e.GetName());

        if (row.Kind == ExplorerRow::Object && m_RenameEntity == row.Id) {
            const std::string id = "rename_entity";
            if (!ui.IsActive(id)) ui.SetFocus(id, m_RenameText);
            if (ui.InputText(id, m_RenameText, tx - 3, ry + 1, w - (tx - x) - 6, RowH - 2)) {
                if (!m_RenameText.empty() && m_RenameText != e.GetName()) { RecordUndo(); scene.GetEntity(row.Id).Get<NameComponent>().Name = m_RenameText; }
                m_RenameEntity = {};
            } else if (!ui.IsActive(id)) {
                m_RenameEntity = {};   // cancelled (Esc)
            }
        } else {
            r.Text(tx, ry + (RowH - r.LineHeight()) * 0.5f, name, selected ? Vec4(1, 1, 1, 1) : ui.Style.Text);
            if (row.Kind == ExplorerRow::Object) {
                if (auto* sc = e.TryGet<LuauScriptComponent>(); sc && e.Has<MeshRendererComponent>())
                    r.IconImage(Python::IsPythonScript(sc->ScriptPath) ? Icon::PythonScript : Icon::Script, tx + r.TextWidth(name) + 6, ry + 4, 14, {1, 1, 1, 0.8f});
            }
        }

        if (!hovered) continue;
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
            const float ry = listY + 2 + dropRow * RowH - m_ExplorerScroll;
            r.RectOutline(x + 3, ry, w - 6, RowH, ui.Style.Accent, 1.5f, 3);
        }
        if (Entity d = scene.GetEntity(m_DragEntity)) {
            const std::string label = "Move " + d.GetName();
            r.Rect(mouse.x + 12, mouse.y + 8, r.TextWidth(label, 0.85f) + 12, r.LineHeight(0.85f) + 6, {0.1f, 0.1f, 0.12f, 0.9f}, 4);
            r.Text(mouse.x + 18, mouse.y + 11, label, ui.Style.Text, 0.85f);
        }
    }
    if (!ui.MouseDown()) {
        if (m_Dragging && dropRow >= 0) {
            Entity child = scene.GetEntity(m_DragEntity);
            Entity parent = rows[dropRow].Kind == ExplorerRow::Object ? scene.GetEntity(rows[dropRow].Id) : Entity();
            if (child && (!parent || parent.GetID() != child.GetID()) && child.Transform().Parent != (parent ? parent.GetID() : EntityID())) {
                RecordUndo();
                Reparent(child, parent);
                m_Status = parent ? "Moved '" + child.GetName() + "' into '" + parent.GetName() + "'" : "Moved '" + child.GetName() + "' to Workspace";
            }
        }
        m_Dragging = false;
        m_DragEntity = {};
    }
    r.PopClip();

    if (maxScroll > 0.0f) {
        const float thumb = std::max(20.0f, listH * listH / content);
        r.Rect(x + w - 6, listY + (listH - thumb) * (m_ExplorerScroll / maxScroll), 4, thumb, ui.Style.TextDim * Vec4(1, 1, 1, 0.6f), 2);
    }
    ui.EndDock();
}

void EditorApp::DrawEntityContextMenu(UIContext& ui) {
    if (!ui.BeginPopup("entity", 220.0f)) return;
    Entity e = GetScene()->GetEntity(m_ContextEntity);
    const bool edit = !m_Playing && (bool)e;
    if (ui.MenuItem("Rename", "F2", false, edit)) { m_RenameEntity = m_ContextEntity; m_RenameText = e.GetName(); }
    if (ui.MenuItem("Duplicate", "Ctrl+D", false, edit)) { Select(m_ContextEntity); DuplicateSelected(); }
    if (ui.MenuItem("Delete", "Del", false, edit)) { Select(m_ContextEntity); DeleteSelected(); }
    ui.MenuSeparator();
    if (ui.MenuItem("Group", "Ctrl+G", false, edit)) { Select(m_ContextEntity); GroupSelected(); }
    if (ui.MenuItem("Move to Workspace", "", false, edit && e && !e.Transform().Parent.IsNull())) { RecordUndo(); Reparent(e, Entity()); }
    if (ui.MenuItem("Insert Part Inside", "", false, edit)) {
        Entity parent = e;
        Entity part = SpawnPrimitive("Cube", false);
        if (part && parent) Reparent(part, parent);
    }
    ui.MenuSeparator();
    if (ui.MenuItem("Focus", "F", false, (bool)e)) { Select(m_ContextEntity); FocusSelected(); }
    if (e && e.Has<LuauScriptComponent>() && ui.MenuItem("Edit Script")) OpenScript(e.Get<LuauScriptComponent>().ScriptPath);
    ui.EndPopup();
}

// =============================================================================
// Properties
// =============================================================================
void EditorApp::DrawProperties(UIContext& ui, float x, float y, float w, float h) {
    bool open = true;
    ui.BeginDock("Properties", Icon::Properties, x, y, w, h, &open);
    if (!open) { m_Settings.ShowProperties = false; m_Settings.Save(); }
    ui.ConsumeActivated();   // only count activations of the fields below
    UIRenderer& r = ui.Renderer();
    const UIStyle& st = ui.Style;
    Scene& scene = *GetScene();
    const float top = y + DockHeader;
    const float viewH = h - DockHeader;
    if (ui.IsHovered(x, top, w, viewH)) m_PropertiesScroll -= Input::GetScrollDelta() * RowH * 3;
    m_PropertiesScroll = std::max(0.0f, m_PropertiesScroll);
    float cy = top + 6 - m_PropertiesScroll;
    const float pad = 8.0f;
    const float labelW = std::max(90.0f, std::floor(w * 0.4f));
    const float vx = x + labelW, vw = w - labelW - pad - 4;
    const bool edit = !m_Playing;

    auto undo = [&] { if (ui.ConsumeActivated()) RecordUndo(); };
    auto label = [&](const std::string& text) {
        r.Text(x + pad + 10, cy + (RowH - r.LineHeight(0.92f)) * 0.5f, text, st.TextDim, 0.92f);
    };
    // Category header; returns true when expanded. `removable` adds an X button.
    auto category = [&](const std::string& name, Icon icon, bool* remove = nullptr) {
        cy += 4;
        const bool closed = m_ClosedCategories.count(name) > 0;
        r.Rect(x + 4, cy, w - 8, RowH + 2, st.PanelHeader, 3);
        r.IconImage(closed ? Icon::ArrowRight : Icon::ArrowDown, x + 8, cy + 6, 11);
        r.IconImage(icon, x + 22, cy + 3, 16);
        r.Text(x + 44, cy + (RowH + 2 - r.LineHeight()) * 0.5f, name, st.Text);
        if (remove && edit && ui.IconButton(Icon::Close, x + w - 26, cy + 2, 18, false, "Remove " + name)) *remove = true;
        else if (ui.IsClicked(x + 4, cy, w - 34, RowH + 2)) { if (closed) m_ClosedCategories.erase(name); else m_ClosedCategories.insert(name); }
        cy += RowH + 6;
        return !closed;
    };
    auto rowEnd = [&] { cy += RowH + 4; };
    auto floatRow = [&](const std::string& text, const std::string& id, float value, float speed, const char* fmt, float mn, float mx, float& out) {
        label(text);
        bool changed = ui.DragFloat(id, value, vx, cy, vw, RowH, speed, fmt, nullptr, mn, mx);
        undo();
        rowEnd();
        if (changed && edit) { out = value; return true; }
        return false;
    };
    auto vec3Row = [&](const std::string& text, const std::string& id, Vec3 value, float speed, const char* fmt, float mn, float mx, Vec3& out) {
        label(text);
        const float fw = (vw - 6) / 3.0f;
        const Vec4* colors[3] = {&st.AxisX, &st.AxisY, &st.AxisZ};
        const char* axes[3] = {"X", "Y", "Z"};
        bool changed = false;
        for (int i = 0; i < 3; ++i) {
            changed |= ui.DragFloat(id + "_" + axes[i], value[i], vx + i * (fw + 3), cy, fw, RowH, speed, fmt, colors[i], mn, mx);
            undo();
        }
        rowEnd();
        if (changed && edit) { out = value; return true; }
        return false;
    };
    auto boolRow = [&](const std::string& text, const std::string& id, bool value, bool& out) {
        label(text);
        const bool changed = ui.CheckboxAt(id, value, vx, cy + 2, RowH - 4);
        ui.ConsumeActivated();
        rowEnd();
        if (changed && edit) { RecordUndo(); out = value; return true; }
        return false;
    };
    auto comboRow = [&](const std::string& text, const std::string& id, int value, const std::vector<std::string>& options, int& out) {
        label(text);
        const bool changed = ui.Combo(id, value, options, vx, cy, vw, RowH);
        ui.ConsumeActivated();
        rowEnd();
        if (changed && edit) { RecordUndo(); out = value; return true; }
        return false;
    };
    auto colorRow = [&](const std::string& text, const std::string& id, Vec3 value, int paletteTarget, Vec3& out) {
        label(text);
        const float sw = 30.0f;
        r.Rect(vx, cy + 2, sw, RowH - 4, {value.x, value.y, value.z, 1}, 3);
        r.RectOutline(vx, cy + 2, sw, RowH - 4, st.FieldBorder, 1, 3);
        if (edit && ui.IsClicked(vx, cy + 2, sw, RowH - 4)) {
            m_PaletteTarget = paletteTarget;
            m_PaletteEntity = m_Selected;
            m_PaletteAnchor = {vx, cy + RowH};
        }
        const float fw = (vw - sw - 8) / 3.0f;
        Vec3 c255 = value * 255.0f;
        const Vec4* colors[3] = {&st.AxisX, &st.AxisY, &st.AxisZ};
        const char* axes[3] = {"R", "G", "B"};
        bool changed = false;
        for (int i = 0; i < 3; ++i) {
            changed |= ui.DragFloat(id + "_" + axes[i], c255[i], vx + sw + 6 + i * (fw + 1), cy, fw, RowH, 1.0f, "%.0f", colors[i], 0.0f, 255.0f);
            undo();
        }
        rowEnd();
        if (changed && edit) { out = c255 / 255.0f; return true; }
        return false;
    };

    if (m_LightingSelected) {
        DrawEnvironmentProperties(ui, x, cy, w);
    } else if (Entity e = scene.GetEntity(m_Selected); !e) {
        r.IconImage(Icon::Info, x + pad, cy + 2, 16, {1, 1, 1, 0.6f});
        r.Text(x + pad + 22, cy + 2, "Select an object in the Explorer", st.TextDim, 0.92f);
        r.Text(x + pad + 22, cy + 20, "or click one in the viewport.", st.TextDim, 0.92f);
        cy += 44;
    } else {
        // ---- header ----
        r.IconImage(EntityIcon(e), x + pad, cy + 2, 20);
        r.Text(x + pad + 28, cy + 4, e.GetName(), st.Text, 1.05f);
        const std::string type = EntityType(e);
        r.Text(x + w - pad - r.TextWidth(type, 0.85f), cy + 6, type, st.TextDim, 0.85f);
        cy += 30;

        // ---- Data ----
        if (category("Data", Icon::Properties)) {
            label("Name");
            std::string name = e.GetName();
            if (ui.InputText("prop_name", name, vx, cy, vw, RowH) && edit && !name.empty()) e.Get<NameComponent>().Name = name;
            undo();
            rowEnd();
            label("Parent");
            Entity parent = scene.GetEntity(e.Transform().Parent);
            r.Text(vx + 4, cy + (RowH - r.LineHeight(0.92f)) * 0.5f, parent ? parent.GetName() : "Workspace", st.Text, 0.92f);
            rowEnd();
        }

        // ---- Transform ----
        auto& t = e.Transform();
        if (category("Transform", Icon::Move)) {
            Vec3 v;
            if (vec3Row("Position", "pos", t.Position, 0.05f, "%.2f", -1e6f, 1e6f, v)) { t.Position = v; t.PrevPosition = v; }
            const bool rotActive = ui.IsActive("rot_X") || ui.IsActive("rot_Y") || ui.IsActive("rot_Z");
            if (m_EulerEntity != e.GetID() || !rotActive) { m_EulerCache = t.GetEulerDegrees(); m_EulerEntity = e.GetID(); }
            if (vec3Row("Rotation", "rot", m_EulerCache, 0.5f, "%.1f", -1e5f, 1e5f, v)) { m_EulerCache = v; t.SetEulerDegrees(v); }
            if (vec3Row("Size", "scale", t.Scale, 0.02f, "%.2f", 0.01f, 1e5f, v)) t.Scale = v;
        }

        // ---- Appearance ----
        if (auto* mr = e.TryGet<MeshRendererComponent>()) {
            bool remove = false;
            if (category("Appearance", Icon::Material, &remove)) {
                RefreshProjectFiles();
                int mi = 0;
                const std::vector<std::string>& meshes = OptionsWith(m_MeshOptions, mr->MeshName, mi);
                if (comboRow("Mesh", "prop_mesh", mi, meshes, mi)) {
                    mr->MeshName = meshes[mi];
                    mr->MeshAsset = scene.GetAssets().GetMesh(mr->MeshName);
                }

                Vec3 c;
                if (colorRow("Color", "tint", Vec3(mr->Tint.x, mr->Tint.y, mr->Tint.z), 1, c)) mr->Tint = {c.x, c.y, c.z, mr->Tint.w};

                // Material edits get an own copy (materials are shared between objects with equal settings).
                auto ownMaterial = [&] {
                    if (!mr->MaterialAsset) mr->MaterialAsset = CreateRef<Material>();
                    else mr->MaterialAsset = CreateRef<Material>(*mr->MaterialAsset);
                };
                if (mr->MaterialAsset) {
                    Material& mat = *mr->MaterialAsset;
                    float f;
                    if (floatRow("Roughness", "rough", mat.Roughness, 0.005f, "%.2f", 0.0f, 1.0f, f)) { ownMaterial(); mr->MaterialAsset->Roughness = f; }
                    if (floatRow("Metallic", "metal", mr->MaterialAsset->Metallic, 0.005f, "%.2f", 0.0f, 1.0f, f)) { ownMaterial(); mr->MaterialAsset->Metallic = f; }
                    const std::string& cur = mr->MaterialAsset->AlbedoMap ? mr->MaterialAsset->AlbedoMap->GetPath() : m_TextureOptions[0];
                    int ti = 0;
                    const std::vector<std::string>& textures = OptionsWith(m_TextureOptions, cur.empty() ? m_TextureOptions[0] : cur, ti);
                    if (comboRow("Texture", "prop_tex", ti, textures, ti)) {
                        ownMaterial();
                        mr->MaterialAsset->AlbedoMap = ti == 0 ? nullptr : scene.GetAssets().GetTexture(textures[ti]);
                    }
                    if (mr->MaterialAsset->AlbedoMap) {
                        Vec3 tiling(mr->MaterialAsset->Tiling.x, mr->MaterialAsset->Tiling.y, 0.0f);
                        label("Tiling");
                        const float fw = (vw - 3) / 2.0f;
                        bool ch = ui.DragFloat("tile_X", tiling.x, vx, cy, fw, RowH, 0.05f, "%.2f", &st.AxisX, 0.01f, 1000.0f); undo();
                        ch |= ui.DragFloat("tile_Y", tiling.y, vx + fw + 3, cy, fw, RowH, 0.05f, "%.2f", &st.AxisY, 0.01f, 1000.0f); undo();
                        rowEnd();
                        if (ch && edit) { ownMaterial(); mr->MaterialAsset->Tiling = {tiling.x, tiling.y}; }
                    }
                    Vec3 em;
                    const Vec3 curEm = mr->MaterialAsset->Emissive;
                    if (vec3Row("Glow", "glow", curEm, 0.02f, "%.2f", 0.0f, 100.0f, em)) { ownMaterial(); mr->MaterialAsset->Emissive = em; }
                    bool b;
                    if (boolRow("Cast Shadow", "shadow", mr->MaterialAsset->CastShadows, b)) { ownMaterial(); mr->MaterialAsset->CastShadows = b; }
                    if (boolRow("Unlit", "unlit", mr->MaterialAsset->Unlit, b)) { ownMaterial(); mr->MaterialAsset->Unlit = b; }
                }
                bool vis;
                if (boolRow("Visible", "visible", mr->Visible, vis)) mr->Visible = vis;
            }
            if (remove) { RecordUndo(); e.Remove<MeshRendererComponent>(); }
        }

        // ---- Physics ----
        if (auto* rb = e.TryGet<RigidBodyComponent>()) {
            bool remove = false;
            if (category("Rigid Body", Icon::Ball, &remove)) {
                int type = (int)rb->Type;
                if (comboRow("Body Type", "rb_type", type, {"Static", "Dynamic", "Kinematic"}, type)) rb->Type = (BodyType)type;
                float f;
                if (floatRow("Mass", "rb_mass", rb->Mass, 0.05f, "%.2f", 0.01f, 1e5f, f)) rb->Mass = f;
                if (floatRow("Bounciness", "rb_rest", rb->Restitution, 0.005f, "%.2f", 0.0f, 1.0f, f)) rb->Restitution = f;
                if (floatRow("Friction", "rb_fric", rb->Friction, 0.005f, "%.2f", 0.0f, 2.0f, f)) rb->Friction = f;
                if (floatRow("Damping", "rb_damp", rb->LinearDamping, 0.002f, "%.3f", 0.0f, 10.0f, f)) rb->LinearDamping = f;
                if (floatRow("Gravity Scale", "rb_grav", rb->GravityScale, 0.01f, "%.2f", -10.0f, 10.0f, f)) rb->GravityScale = f;
                label("Lock Axes");
                const char* axes[3] = {"X", "Y", "Z"};
                const u8 bits[3] = {RigidBodyComponent::LockX, RigidBodyComponent::LockY, RigidBodyComponent::LockZ};
                for (int i = 0; i < 3; ++i) {
                    bool v = (rb->LockAxes & bits[i]) != 0;
                    const float bx = vx + i * 46.0f;
                    if (ui.CheckboxAt(std::string("lock") + axes[i], v, bx, cy + 2, RowH - 4) && edit) {
                        RecordUndo();
                        rb->LockAxes = v ? u8(rb->LockAxes | bits[i]) : u8(rb->LockAxes & ~bits[i]);
                    }
                    ui.ConsumeActivated();
                    r.Text(bx + RowH, cy + (RowH - r.LineHeight(0.9f)) * 0.5f, axes[i], st.TextDim, 0.9f);
                }
                rowEnd();
            }
            if (remove) { RecordUndo(); e.Remove<RigidBodyComponent>(); }
        }
        if (auto* col = e.TryGet<ColliderComponent>()) {
            bool remove = false;
            if (category("Collider", Icon::Collider, &remove)) {
                int shape = (int)col->Shape;
                if (comboRow("Shape", "col_shape", shape, {"Box", "Sphere"}, shape)) col->Shape = (ColliderShape)shape;
                Vec3 v;
                float f;
                if (col->Shape == ColliderShape::Box) { if (vec3Row("Size", "col_size", col->HalfExtents * 2.0f, 0.01f, "%.2f", 0.01f, 1e5f, v)) col->HalfExtents = v * 0.5f; }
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
            if (category("Light", Icon::Light, &remove)) {
                int type = l->Type == LightType::Directional ? 1 : 0;
                if (comboRow("Type", "light_type", type, {"Point", "Directional (Sun)"}, type)) l->Type = type == 1 ? LightType::Directional : LightType::Point;
                Vec3 c;
                if (colorRow("Color", "lcol", l->Color, 2, c)) l->Color = c;
                float f;
                if (floatRow("Brightness", "light_int", l->Intensity, 0.05f, "%.2f", 0.0f, 1000.0f, f)) l->Intensity = f;
                if (l->Type == LightType::Point) { if (floatRow("Range", "light_range", l->Range, 0.05f, "%.1f", 0.1f, 1000.0f, f)) l->Range = f; }
                else { bool b; if (boolRow("Shadows", "light_shadow", l->CastShadows, b)) l->CastShadows = b; }
            }
            if (remove) { RecordUndo(); e.Remove<LightComponent>(); }
        }

        // ---- Camera ----
        if (auto* cam = e.TryGet<CameraComponent>()) {
            bool remove = false;
            if (category("Camera", Icon::Camera, &remove)) {
                int proj = cam->Settings.Type == Camera::Projection::Orthographic ? 1 : 0;
                if (comboRow("Projection", "cam_proj", proj, {"Perspective", "Orthographic (2D)"}, proj))
                    cam->Settings.Type = proj ? Camera::Projection::Orthographic : Camera::Projection::Perspective;
                float f;
                if (proj == 0) { if (floatRow("Field of View", "cam_fov", Degrees(cam->Settings.FieldOfView), 0.2f, "%.0f", 10.0f, 150.0f, f)) cam->Settings.FieldOfView = Radians(f); }
                else if (floatRow("Ortho Size", "cam_ortho", cam->Settings.OrthoSize, 0.05f, "%.1f", 0.1f, 1000.0f, f)) cam->Settings.OrthoSize = f;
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
            if (category(py ? "Python Script" : "Luau Script", py ? Icon::PythonScript : Icon::Script, &remove)) {
                RefreshProjectFiles();
                int si = 0;
                const std::vector<std::string>& scripts = OptionsWith(m_ScriptFiles, sc->ScriptPath, si);
                if (comboRow("Source", "script_path", si, scripts, si)) sc->ScriptPath = scripts[si];
                label("Open");
                const float bw = (vw - 4) / 2.0f;
                if (ui.IsClicked(vx, cy, bw, RowH)) OpenScript(sc->ScriptPath);
                if (ui.IsClicked(vx + bw + 4, cy, bw, RowH)) LapisApp::OpenInVSCode(m_Project.Path(sc->ScriptPath));
                for (int i = 0; i < 2; ++i) {
                    const float bx = vx + i * (bw + 4);
                    const bool hov = ui.IsHovered(bx, cy, bw, RowH);
                    r.Rect(bx, cy, bw, RowH, hov ? st.Hover : st.Button, st.Rounding);
                    const char* t2 = i == 0 ? "Edit here" : "VS Code";
                    r.Text(bx + (bw - r.TextWidth(t2, 0.9f)) * 0.5f, cy + (RowH - r.LineHeight(0.9f)) * 0.5f, t2, st.Text, 0.9f);
                }
                rowEnd();
            }
            if (remove) { RecordUndo(); e.Remove<LuauScriptComponent>(); }
        }

        // ---- Add component ----
        cy += 8;
        if (edit) {
            const float bw = std::min(220.0f, w - 2 * pad);
            const float bx = x + (w - bw) * 0.5f;
            const bool hov = ui.IsHovered(bx, cy, bw, 28);
            r.Rect(bx, cy, bw, 28, hov ? st.Hover : st.Button, st.Rounding);
            r.IconImage(Icon::Plus, bx + 10, cy + 6, 16);
            r.Text(bx + 34, cy + (28 - r.LineHeight()) * 0.5f, "Add Component", st.Text);
            if (hov && ui.MousePressed()) ui.OpenPopup("addcomp", bx, cy + 30);
            cy += 36;
        }
    }

    // Scroll range
    const float contentH = cy + m_PropertiesScroll - top + 8;
    const float maxScroll = std::max(0.0f, contentH - viewH);
    if (m_PropertiesScroll > maxScroll) m_PropertiesScroll = maxScroll;
    if (maxScroll > 0.0f) {
        const float thumb = std::max(20.0f, viewH * viewH / contentH);
        r.Rect(x + w - 5, top + (viewH - thumb) * (m_PropertiesScroll / maxScroll), 3, thumb, st.TextDim * Vec4(1, 1, 1, 0.6f), 1.5f);
    }
    ui.EndDock();
}

void EditorApp::DrawEnvironmentProperties(UIContext& ui, float x, float& cy, float w) {
    UIRenderer& r = ui.Renderer();
    const UIStyle& st = ui.Style;
    Environment& env = GetScene()->Env;
    const float pad = 8.0f, labelW = std::max(90.0f, std::floor(w * 0.4f));
    const float vx = x + labelW, vw = w - labelW - pad - 4;
    const bool edit = !m_Playing;
    r.IconImage(Icon::Sun, x + pad, cy + 2, 20);
    r.Text(x + pad + 28, cy + 4, "Lighting", st.Text, 1.05f);
    r.Text(x + w - pad - r.TextWidth("Environment", 0.85f), cy + 6, "Environment", st.TextDim, 0.85f);
    cy += 32;
    auto label = [&](const char* t) { r.Text(x + pad + 10, cy + (RowH - r.LineHeight(0.92f)) * 0.5f, t, st.TextDim, 0.92f); };
    auto colorRow = [&](const char* name, const std::string& id, Vec3& c) {
        label(name);
        // Linear HDR color, shown as 0-255 of the displayed (clamped) value.
        const float sw = 30.0f;
        const Vec3 shown = {std::sqrt(Clamp(c.x, 0.0f, 1.0f)), std::sqrt(Clamp(c.y, 0.0f, 1.0f)), std::sqrt(Clamp(c.z, 0.0f, 1.0f))};
        r.Rect(vx, cy + 2, sw, RowH - 4, {shown.x, shown.y, shown.z, 1}, 3);
        const float fw = (vw - sw - 8) / 3.0f;
        const Vec4* colors[3] = {&st.AxisX, &st.AxisY, &st.AxisZ};
        const char* axes[3] = {"R", "G", "B"};
        for (int i = 0; i < 3; ++i) {
            float v = c[i];
            if (ui.DragFloat(id + "_" + axes[i], v, vx + sw + 6 + i * (fw + 1), cy, fw, RowH, 0.005f, "%.2f", colors[i], 0.0f, 20.0f) && edit) c[i] = v;
            if (ui.ConsumeActivated()) RecordUndo();
        }
        cy += RowH + 4;
    };
    auto floatRow = [&](const char* name, const std::string& id, float& value, float speed, const char* fmt, float mn, float mx) {
        label(name);
        float v = value;
        if (ui.DragFloat(id, v, vx, cy, vw, RowH, speed, fmt, nullptr, mn, mx) && edit) value = v;
        if (ui.ConsumeActivated()) RecordUndo();
        cy += RowH + 4;
    };
    colorRow("Sky (top)", "env_zenith", env.SkyZenith);
    colorRow("Sky (horizon)", "env_horizon", env.SkyHorizon);
    colorRow("Ground", "env_ground", env.SkyGround);
    floatRow("Ambient", "env_ambient", env.AmbientIntensity, 0.005f, "%.2f", 0.0f, 5.0f);
    floatRow("Reflections", "env_reflect", env.ReflectionIntensity, 0.005f, "%.2f", 0.0f, 5.0f);
    floatRow("Fog Density", "env_fog", env.FogDensity, 0.0002f, "%.4f", 0.0f, 0.5f);
    floatRow("Exposure", "env_exposure", env.Exposure, 0.005f, "%.2f", 0.05f, 10.0f);
    cy += 6;
    r.Text(x + pad, cy, "Saved with the scene. The sun is the", st.TextDim, 0.85f);
    r.Text(x + pad, cy + 16, "Directional light object in Workspace.", st.TextDim, 0.85f);
    cy += 36;
}

void EditorApp::DrawAddComponentMenu(UIContext& ui) {
    if (!ui.BeginPopup("addcomp", 240.0f)) return;
    Entity e = GetScene()->GetEntity(m_Selected);
    Scene& s = *GetScene();
    if (!e) { ui.MenuItem("(nothing selected)", "", false, false); ui.EndPopup(); return; }
    if (ui.MenuItem("Mesh (Part)", "", false, !e.Has<MeshRendererComponent>())) {
        RecordUndo();
        auto& mr = e.Add<MeshRendererComponent>();
        mr.MeshName = "Cube";
        mr.MeshAsset = s.GetAssets().GetMesh("Cube");
        mr.MaterialAsset = Material::Create(e.GetName(), {1, 1, 1, 1}, 0.5f);
        mr.Tint = {0.64f, 0.66f, 0.7f, 1.0f};
    }
    if (ui.MenuItem("Collider", "", false, !e.Has<ColliderComponent>())) {
        RecordUndo();
        auto& c = e.Add<ColliderComponent>();
        if (auto* mr = e.TryGet<MeshRendererComponent>(); mr && mr->MeshName == "Sphere") c.Shape = ColliderShape::Sphere;
    }
    if (ui.MenuItem("Rigid Body (physics)", "", false, !e.Has<RigidBodyComponent>())) {
        RecordUndo();
        e.Add<RigidBodyComponent>();
        if (!e.Has<ColliderComponent>()) e.Add<ColliderComponent>();
    }
    if (ui.MenuItem("Light", "", false, !e.Has<LightComponent>())) { RecordUndo(); e.Add<LightComponent>(); }
    if (ui.MenuItem("Camera", "", false, !e.Has<CameraComponent>())) { RecordUndo(); e.Add<CameraComponent>().Primary = !s.GetPrimaryCameraEntity(); }
    ui.MenuSeparator();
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
    const int count = (int)(sizeof(kPalette) / sizeof(kPalette[0]));
    const float cell = 26.0f, gap = 4.0f;
    const float w = cols * (cell + gap) + gap + 4, h = static_cast<float>((count + cols - 1) / cols) * (cell + gap) + gap + 28;   // whole rows
    const float x = std::min(m_PaletteAnchor.x, ui.Width() - w - 4);
    const float y = std::min(m_PaletteAnchor.y + 2, ui.Height() - h - 4);
    ui.BeginOverlay(x, y, w, h);
    r.Text(x + 8, y + 6, "Pick a color", ui.Style.TextDim, 0.85f);
    bool picked = false;
    for (int i = 0; i < count; ++i) {
        const float cx = x + gap + 2 + (i % cols) * (cell + gap), cy = y + 26 + static_cast<float>(i / cols) * (cell + gap);
        const Vec3& c = kPalette[i];
        const bool hov = ui.IsHovered(cx, cy, cell, cell);
        r.Rect(cx, cy, cell, cell, {c.x, c.y, c.z, 1}, 4);
        if (hov) r.RectOutline(cx - 1, cy - 1, cell + 2, cell + 2, {1, 1, 1, 1}, 2, 5);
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
// Toolbox
// =============================================================================
namespace {
    enum class ToolAction : u8 { Part, Sphere, Plane, Crate, Ball, Empty, PointLight, Sun, Camera, SpawnPoint, Trigger, Script };
    struct ToolItem { Icon Ic; const char* Label; ToolAction Action; };
    constexpr ToolItem kPartItems[] = {
        {Icon::Part, "Part", ToolAction::Part},       {Icon::Sphere, "Sphere", ToolAction::Sphere}, {Icon::Terrain, "Plane", ToolAction::Plane},
        {Icon::Crate, "Crate", ToolAction::Crate},    {Icon::Ball, "Ball", ToolAction::Ball},       {Icon::Folder, "Empty", ToolAction::Empty},
    };
    constexpr ToolItem kLightItems[] = {
        {Icon::Light, "Point Light", ToolAction::PointLight}, {Icon::Sun, "Sun", ToolAction::Sun}, {Icon::Camera, "Camera", ToolAction::Camera},
    };
    constexpr ToolItem kGameplayItems[] = {
        {Icon::Spawn, "Spawn Point", ToolAction::SpawnPoint}, {Icon::Collider, "Trigger", ToolAction::Trigger}, {Icon::Script, "Script", ToolAction::Script},
    };

    // Longest prefix of `text` that fits in `maxWidth` (with ".." appended when cut).
    std::string_view FitLabel(UIRenderer& r, std::string_view text, float scale, float maxWidth, bool& cut) {
        cut = false;
        if (r.TextWidth(text, scale) <= maxWidth) return text;
        cut = true;
        const float dots = r.TextWidth("..", scale);
        size_t n = text.size();
        while (n > 1 && r.TextWidth(text.substr(0, n), scale) + dots > maxWidth) --n;
        return text.substr(0, n);
    }
}

void EditorApp::RunToolAction(int action) {
    switch ((ToolAction)action) {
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
    }
}

void EditorApp::DrawToolbox(UIContext& ui, float x, float y, float w, float h) {
    bool open = true;
    ui.BeginDock("Toolbox", Icon::Toolbox, x, y, w, h, &open);
    if (!open) { m_Settings.ShowToolbox = false; m_Settings.Save(); }
    UIRenderer& r = ui.Renderer();
    const UIStyle& st = ui.Style;
    float cy = y + DockHeader + 6;
    ui.InputText("toolbox_filter", m_ToolboxFilter, x + 6, cy, w - 12, 24, "Search toolbox", UIContext::InputLive);
    if (m_ToolboxFilter.empty()) r.IconImage(Icon::Search, x + w - 28, cy + 4, 16, {1, 1, 1, 0.6f});
    cy += 30;
    const float listY = cy, listH = std::max(0.0f, y + h - cy);
    if (ui.IsHovered(x, listY, w, listH)) m_ToolboxScroll -= Input::GetScrollDelta() * 40.0f;
    m_ToolboxScroll = std::max(0.0f, m_ToolboxScroll);
    r.PushClip(x, listY, w, listH);
    cy -= m_ToolboxScroll;

    const bool edit = !m_Playing;
    // One grid section. `item(i)` gives {icon, label}; `activate(i)` runs the item.
    // Filtered indices go into a reused scratch vector (no per-frame allocation).
    auto grid = [&](std::string_view title, size_t count, auto&& item, auto&& activate) {
        m_ToolboxShown.clear();
        for (size_t i = 0; i < count; ++i)
            if (ContainsNoCase(item(i).second, m_ToolboxFilter)) m_ToolboxShown.push_back((u32)i);
        if (m_ToolboxShown.empty()) return;
        r.Text(x + 10, cy + 4, title, st.TextDim, 0.85f);
        r.Rect(x + 12 + r.TextWidth(title, 0.85f) + 6, cy + 11, w - r.TextWidth(title, 0.85f) - 36, 1, st.Separator);
        cy += 24;
        const float cell = 70.0f, cellH = 74.0f;
        const int cols = std::max(1, (int)((w - 12) / cell));
        const float cw = (w - 12) / cols;
        for (size_t k = 0; k < m_ToolboxShown.size(); ++k) {
            const u32 i = m_ToolboxShown[k];
            const auto [icon, label] = item(i);
            const float cx = x + 6 + static_cast<float>(k % cols) * cw, ccy = cy + static_cast<float>(k / cols) * cellH;
            const bool hov = edit && ui.IsHovered(cx + 2, ccy, cw - 4, cellH - 4);
            r.Rect(cx + 2, ccy, cw - 4, cellH - 4, hov ? st.HoverFill * Vec4(1, 1, 1, 2.0f) : st.PanelAlt, 6);
            if (hov) r.RectOutline(cx + 2, ccy, cw - 4, cellH - 4, st.Accent * Vec4(1, 1, 1, 0.6f), 1, 6);
            r.IconImage(icon, cx + (cw - 36) * 0.5f, ccy + 7, 36, edit ? Vec4(1.0f) : Vec4(1, 1, 1, 0.4f));
            bool cut = false;
            const std::string_view shown = FitLabel(r, label, 0.8f, cw - 8, cut);
            const float tw = r.TextWidth(shown, 0.8f) + (cut ? r.TextWidth("..", 0.8f) : 0.0f);
            const float tx = r.Text(cx + (cw - tw) * 0.5f, ccy + cellH - 24, shown, st.Text, 0.8f);
            if (cut) r.Text(tx, ccy + cellH - 24, "..", st.Text, 0.8f);
            if (hov) {
                ui.BlockMouse(cx, ccy, cw, cellH);
                if (ui.MousePressed()) activate(i);
            }
        }
        cy += static_cast<float>((m_ToolboxShown.size() + cols - 1) / cols) * cellH + 8;   // whole rows
    };
    auto section = [&](std::string_view title, const auto& items) {
        grid(title, std::size(items),
             [&](size_t i) { return std::pair<Icon, std::string_view>(items[i].Ic, items[i].Label); },
             [&](size_t i) { RunToolAction((int)items[i].Action); });
    };
    section("Parts", kPartItems);
    section("Lighting & Camera", kLightItems);
    section("Gameplay", kGameplayItems);

    RefreshProjectFiles();
    if (!m_Project.Directory.empty()) {
        if (m_ModelFiles.empty() && m_ToolboxFilter.empty()) {
            r.Text(x + 10, cy + 4, "Project Models", st.TextDim, 0.85f);
            r.Text(x + 10, cy + 24, "No models yet. Use Model > Import", st.TextDim, 0.8f);
            r.Text(x + 10, cy + 40, "(.obj / .glb) or put files in Models/.", st.TextDim, 0.8f);
            cy += 62;
        } else {
            grid("Project Models", m_ModelFiles.size(),
                 [&](size_t i) { return std::pair<Icon, std::string_view>(m_ModelIcons[i], m_ModelNames[i]); },
                 [&](size_t i) {
                     if (Entity e = SpawnPrimitive(m_ModelFiles[i], false, m_ModelNames[i])) {
                         e.Get<MeshRendererComponent>().Tint = Vec4(1.0f);
                         e.Transform().Scale = Vec3(1.0f);
                     }
                 });
        }
    }

    const float contentH = cy + m_ToolboxScroll - listY;
    const float maxScroll = std::max(0.0f, contentH - listH);
    if (m_ToolboxScroll > maxScroll) m_ToolboxScroll = maxScroll;
    r.PopClip();
    ui.EndDock();
}

// =============================================================================
// Output + command bar
// =============================================================================
void EditorApp::DrawOutput(UIContext& ui, float x, float y, float w, float h) {
    bool open = true;
    ui.BeginDock("Output", Icon::Output, x, y, w, h, &open);
    if (!open) { m_Settings.ShowOutput = false; m_Settings.Save(); }
    UIRenderer& r = ui.Renderer();
    const UIStyle& st = ui.Style;

    // Header tools (right side of the title bar).
    float hx = x + w - 30 - 66;
    {
        const bool hov = ui.IsHovered(hx, y + 3, 60, 20);
        r.Rect(hx, y + 3, 60, 20, hov ? st.Hover : st.Button, 3);
        r.Text(hx + (60 - r.TextWidth("Clear", 0.85f)) * 0.5f, y + 3 + (20 - r.LineHeight(0.85f)) * 0.5f, "Clear", st.Text, 0.85f);
        if (hov && ui.MousePressed()) {
            std::lock_guard<std::mutex> lock(m_LogMutex);
            m_Log.clear();
            m_LogWarnings = m_LogErrors = 0;
        }
        hx -= 112;
        bool errorsOnly = m_OutputErrorsOnly;
        if (ui.CheckboxAt("out_err", errorsOnly, hx, y + 5, 16)) m_OutputErrorsOnly = errorsOnly;
        r.Text(hx + 22, y + (DockHeader - r.LineHeight(0.85f)) * 0.5f, "Problems only", st.TextDim, 0.85f);
    }

    const float cmdH = 26.0f;
    const float listY = y + DockHeader + 2, listH = std::max(0.0f, h - DockHeader - cmdH - 8);
    const float lineH = r.LineHeight(0.88f) + 2;
    // Copy only the lines on screen (log lines can arrive from worker threads,
    // so the lock is held briefly; the scratch vectors keep their capacity).
    size_t total = 0;
    {
        std::lock_guard<std::mutex> lock(m_LogMutex);
        m_OutputIndex.clear();
        if (m_OutputErrorsOnly) {
            for (u32 i = 0; i < (u32)m_Log.size(); ++i)
                if (m_Log[i].Level >= LogLevel::Warn) m_OutputIndex.push_back(i);
            total = m_OutputIndex.size();
        } else {
            total = m_Log.size();
        }
        const float content = total * lineH + 6;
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
            const LogLine& src = m_Log[m_OutputErrorsOnly ? m_OutputIndex[m_OutputFirst + k] : (size_t)m_OutputFirst + k];
            m_OutputVisible[k].Level = src.Level;
            m_OutputVisible[k].Text.assign(src.Text);   // reuses the string's buffer
        }
        m_OutputVisibleCount = count;
    }

    r.Rect(x, listY, w, listH, st.Field);
    r.PushClip(x, listY, w, listH);
    for (size_t k = 0; k < m_OutputVisibleCount; ++k) {
        const LogLine& l = m_OutputVisible[k];
        const float ly = listY + 3 + (m_OutputFirst + (int)k) * lineH - m_OutputScroll;
        Vec4 color = st.Text;
        if (l.Level == LogLevel::Warn) color = {1.0f, 0.78f, 0.35f, 1};
        else if (l.Level >= LogLevel::Error) color = {1.0f, 0.45f, 0.42f, 1};
        else if (l.Level == LogLevel::Trace) color = st.TextDim;
        else if (l.Text.compare(0, 2, "> ") == 0) color = st.Accent;
        if (l.Level >= LogLevel::Warn) r.IconImage(l.Level >= LogLevel::Error ? Icon::Error : Icon::Warning, x + 6, ly + 1, lineH - 3);
        r.Text(x + 24, ly, l.Text, color, 0.88f, 1);
    }
    r.PopClip();

    // Command bar
    const float cyb = y + h - cmdH - 4;
    r.Text(x + 8, cyb + (cmdH - r.LineHeight(0.88f)) * 0.5f, ">", st.Accent, 0.88f, 1);
    std::string& cmd = m_Command;
    if (ui.InputText("command_bar", cmd, x + 22, cyb, w - 30, cmdH, "Run a Luau command  (e.g.  print(Scene.Find(\"Sun\").Position) )")) {
        if (!cmd.empty()) {
            RunCommand(cmd);
            m_CommandHistory.push_back(cmd);
            cmd.clear();
            ui.SetFocus("command_bar", "");
        }
    }
    ui.EndDock();
}

void EditorApp::RunCommand(const std::string& command) {
    LAPIS_INFO("> {}", command);
    m_OutputFollow = true;
    ScriptEngine& se = GetScene()->GetScripts();
    if (!se.RunString(command, "=command")) LAPIS_WARN("The command failed (see the error above)");
}

} // namespace LapisEditor
