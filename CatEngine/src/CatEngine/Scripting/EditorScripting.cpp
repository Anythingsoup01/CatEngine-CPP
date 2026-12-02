#include "cepch.h" // IWYU pragma: keep

#include "EditorScripting.h"

#include "CatEngine/Editor/ImGui/CEImGui.h"
#include "CatEngine/Project/Project.h"
#include "CatEngine/Renderer/Renderer2D.h"
#include "CatEngine/Scene/Entity.h"
#include "CatEngine/Scene/Scene.h"
#include "CatEngine/Scripting/ScriptEngine.h"

#include <Capybara/Core/Capybara.h>
#include <imgui.h>
#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

namespace CatEngine {

namespace {

struct EditorScriptingState {
  EditorScripting::Host Host;
  std::vector<EditorScripting::MenuItem> MenuItems;
  std::vector<EditorScripting::ToolbarButton> ToolbarButtons;
  std::vector<EditorScripting::Window> Windows;

  ScriptFieldSettings *FieldSettings = nullptr;
  std::string *ContextLabel = nullptr;

  bool InGizmos = false;
  glm::vec4 GizmoColor{1.0f};
  std::vector<EditorScripting::GizmoLabel> GizmoLabels;

  bool InHandles = false;
  EditorScripting::ViewportContext Viewport;
  uint64_t HandleOwner = 0;
  bool HandleActive = false;
  int PushedIDs = 0; // (Editor::PushID without its PopID yet)
};

EditorScriptingState s_Editor;

// Widgets need an ImGui window to draw into (the inspector, an editor window). Outside one
// (e.g. called from OnUpdate) they do nothing.
bool InWindow() {
  CE_PROFILE_FUNCTION();
  ImGuiContext *g = ImGui::GetCurrentContext();
  return g && g->WithinFrameScope && g->CurrentWindow && !g->CurrentWindow->SkipItems;
}

bool InWindowAllowCollapsed() {
  CE_PROFILE_FUNCTION();
  ImGuiContext *g = ImGui::GetCurrentContext();
  return g && g->WithinFrameScope && g->CurrentWindow;
}

std::string Str(const char *s) { CE_PROFILE_FUNCTION(); return s ? std::string(s) : std::string(); }

// ---------------------------------------------------------------------------- widgets

void Editor_Label(const char *text) {
  CE_PROFILE_FUNCTION();
  if (InWindow())
    ImGui::TextWrapped("%s", text ? text : "");
}

void Editor_Header(const char *text) {
  CE_PROFILE_FUNCTION();
  if (InWindow())
    ImGui::SeparatorText(text ? text : "");
}

void Editor_Separator() {
  CE_PROFILE_FUNCTION();
  if (InWindow())
    ImGui::Separator();
}

void Editor_Space(float pixels) {
  CE_PROFILE_FUNCTION();
  if (InWindow())
    ImGui::Dummy(ImVec2(0.0f, std::max(pixels, 0.0f)));
}

void Editor_SameLine() {
  CE_PROFILE_FUNCTION();
  if (InWindow())
    ImGui::SameLine();
}

void Editor_HelpBox(const char *text, int32_t type) {
  CE_PROFILE_FUNCTION();
  if (!InWindow())
    return;
  static const ImVec4 colors[3] = {{0.45f, 0.65f, 0.95f, 1.0f}, {0.95f, 0.75f, 0.30f, 1.0f}, {0.95f, 0.40f, 0.40f, 1.0f}};
  static const char *titles[3] = {"Info", "Warning", "Error"};
  type = std::clamp(type, 0, 2);
  ImDrawList *dl = ImGui::GetWindowDrawList();
  const ImVec2 start = ImGui::GetCursorScreenPos();
  const float width = ImGui::GetContentRegionAvail().x;
  ImGui::Indent(10.0f);
  ImGui::Dummy(ImVec2(0.0f, 2.0f));
  ImGui::TextColored(colors[type], "%s", titles[type]);
  ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width - 20.0f);
  ImGui::TextUnformatted(text ? text : "");
  ImGui::PopTextWrapPos();
  ImGui::Dummy(ImVec2(0.0f, 2.0f));
  ImGui::Unindent(10.0f);
  const ImVec2 end(start.x + width, ImGui::GetCursorScreenPos().y);
  dl->AddRect(start, end, ImGui::GetColorU32(ImVec4(colors[type].x, colors[type].y, colors[type].z, 0.6f)), 4.0f);
  dl->AddRectFilled(start, ImVec2(start.x + 3.0f, end.y), ImGui::GetColorU32(colors[type]), 4.0f);
}

bool Editor_Button(const char *label) {
  CE_PROFILE_FUNCTION();
  return InWindow() && ImGui::Button(label ? label : "##Button", ImVec2(-FLT_MIN, 0.0f));
}

bool Editor_Toggle(const char *label, bool *value) { CE_PROFILE_FUNCTION(); return InWindow() && value && ImGuiDraw::CheckBox(Str(label), *value); }

bool Editor_Float(const char *label, float *value, float speed) {
  CE_PROFILE_FUNCTION();
  return InWindow() && value && ImGuiDraw::Vec1(Str(label), *value, speed);
}

bool Editor_Slider(const char *label, float *value, float min, float max) {
  CE_PROFILE_FUNCTION();
  if (!InWindow() || !value)
    return false;
  ImGui::PushID(label ? label : "");
  ImGuiDraw::PropertyLabel(Str(label));
  const bool changed = ImGui::SliderFloat("##v", value, min, max);
  ImGui::PopID();
  return changed;
}

bool Editor_Int(const char *label, int32_t *value) {
  CE_PROFILE_FUNCTION();
  if (!InWindow() || !value)
    return false;
  int v = *value;
  if (!ImGuiDraw::Int1(Str(label), v))
    return false;
  *value = v;
  return true;
}

bool Editor_Vector2(const char *label, glm::vec2 *value) { CE_PROFILE_FUNCTION(); return InWindow() && value && ImGuiDraw::Vec2(Str(label), *value, 0.1f); }
bool Editor_Vector3(const char *label, glm::vec3 *value) { CE_PROFILE_FUNCTION(); return InWindow() && value && ImGuiDraw::Vec3(Str(label), *value, 0.1f); }
bool Editor_Vector4(const char *label, glm::vec4 *value) { CE_PROFILE_FUNCTION(); return InWindow() && value && ImGuiDraw::Vec4(Str(label), *value, 0.1f); }
bool Editor_Color(const char *label, glm::vec4 *value) { CE_PROFILE_FUNCTION(); return InWindow() && value && ImGuiDraw::ColorEdit4(Str(label), *value); }

bool Editor_TextField(const char *label, std::string *value) {
  CE_PROFILE_FUNCTION();
  return InWindow() && value && ImGuiDraw::TextEdit(Str(label), *value);
}

bool Editor_TextArea(const char *label, std::string *value, int32_t lines) {
  CE_PROFILE_FUNCTION();
  if (!InWindow() || !value)
    return false;
  const float height = ImGui::GetTextLineHeight() * (float)std::max(lines, 1) + ImGui::GetStyle().FramePadding.y * 2.0f;
  return ImGuiDraw::MultiLineTextEdit(Str(label), *value, height);
}

bool Editor_Dropdown(const char *label, int32_t *index, const char *const *options, int32_t count) {
  CE_PROFILE_FUNCTION();
  if (!InWindow() || !index || !options || count <= 0)
    return false;
  std::vector<const char *> list(options, options + count);
  int selection = std::clamp(*index, 0, count - 1);
  if (!ImGuiDraw::Combo(Str(label), selection, list))
    return false;
  *index = selection;
  return true;
}

bool Editor_ObjectField(const char *label, uint64_t *id) {
  CE_PROFILE_FUNCTION();
  if (!InWindow() || !id)
    return false;
  Ref<Scene> scene = ScriptEngine::GetMutable().GetSceneContext();
  Entity current = scene && *id ? scene->GetEntityByUUID(*id) : Entity{};
  ImGuiDraw::DataField(Str(label), current ? current.GetName() + " (Object)" : std::string());
  bool changed = false;
  if (ImGui::BeginDragDropTarget()) {
    if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload("SCENE_HIERARCHY_ITEM")) {
      *id = (*(UUID *)payload->Data).uuid();
      changed = true;
    }
    ImGui::EndDragDropTarget();
  }
  // Right-click clears it.
  if (*id && ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
    *id = 0;
    changed = true;
  }
  return changed;
}

bool Editor_PrefabField(const char *label, uint64_t *id) {
  CE_PROFILE_FUNCTION();
  if (!InWindow() || !id)
    return false;
  std::string shown;
  if (*id && Project::GetActive() && Project::GetActive()->GetEditorAssetManager())
    shown = Project::GetActive()->GetEditorAssetManager()->GetMetaData(*id).AssetName + " (Prefab)";
  ImGuiDraw::DataField(Str(label), shown);
  bool changed = false;
  if (ImGui::BeginDragDropTarget()) {
    if (const ImGuiPayload *p = ImGui::AcceptDragDropPayload("ASSET_BROWSER_ITEM")) {
      const char *raw = static_cast<const char *>(p->Data);
      size_t len = (size_t)p->DataSize;
      if (len > 0 && raw[len - 1] == '\0')
        --len;
      uint64_t handle = 0;
      std::from_chars(raw, raw + len, handle);
      auto assetManager = Project::GetActive()->GetEditorAssetManager();
      if (handle && assetManager && assetManager->GetMetaData(handle).Type == AssetType::Prefab) {
        *id = handle;
        changed = true;
      }
    }
    ImGui::EndDragDropTarget();
  }
  if (*id && ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
    *id = 0;
    changed = true;
  }
  return changed;
}

bool Editor_BeginFoldout(const char *label) {
  CE_PROFILE_FUNCTION();
  return InWindowAllowCollapsed() && !ImGui::GetCurrentWindow()->SkipItems &&
         ImGui::TreeNodeEx(label ? label : "##Foldout", ImGuiTreeNodeFlags_SpanAvailWidth);
}

void Editor_EndFoldout() {
  CE_PROFILE_FUNCTION();
  if (InWindowAllowCollapsed())
    ImGui::TreePop();
}

// ---------------------------------------------------------------------------- registration

void Editor_FieldSetting(int32_t kind, float a, float b, const char *text) {
  CE_PROFILE_FUNCTION();
  ScriptFieldSettings *s = s_Editor.FieldSettings;
  if (!s)
    return;
  switch (kind) {
  case 1: s->TextAreaLines = std::max((int)a, 1); break;
  case 2: s->HasRange = true; s->RangeMin = a; s->RangeMax = b; break;
  case 3: s->Tooltip = Str(text); break;
  case 4: s->Header = Str(text); break;
  case 5: s->SpaceAbove = a; break;
  case 6: s->ReadOnly = true; break;
  case 7: s->Hidden = true; break;
  case 8: s->DisplayName = Str(text); break;
  case 9: s->MaxLength = std::max((int)a, 0); break;
  case 10: { // "A|B|C"
    s->Options.clear();
    const std::string list = Str(text);
    for (size_t start = 0; start <= list.size();) {
      size_t end = list.find('|', start);
      if (end == std::string::npos)
        end = list.size();
      s->Options.push_back(list.substr(start, end - start));
      start = end + 1;
    }
    break;
  }
  default: break;
  }
}

// Widgets drawn in a loop share labels: an ID around each keeps them apart.
void Editor_PushID(const char *id) {
  CE_PROFILE_FUNCTION();
  if (InWindow()) {
    ImGui::PushID(id ? id : "");
    ++s_Editor.PushedIDs;
  }
}
void Editor_PopID() {
  CE_PROFILE_FUNCTION();
  if (s_Editor.PushedIDs > 0 && InWindowAllowCollapsed()) {
    ImGui::PopID();
    --s_Editor.PushedIDs;
  }
}

// Shows a window registered with CE_EDITOR_WINDOW (from a menu item, say).
void Editor_OpenWindow(const char *title) {
  CE_PROFILE_FUNCTION();
  for (auto &w : s_Editor.Windows)
    if (title && w.Title == title) {
      w.Open = true;
      ImGui::SetWindowFocus(w.Title.c_str());
    }
}

// What the project chose for a package (ProjectConfig::PackageSettings); saved with the project.
void Editor_SetPackageSetting(const char *package, const char *name, const char *value) {
  CE_PROFILE_FUNCTION();
  if (!package || !name || !*package || !*name || !Project::GetActive())
    return;
  std::string &slot = Project::GetConfig().PackageSettings[package][name];
  if (slot == Str(value))
    return;
  slot = Str(value);
  Project::SaveActive();
}

void Editor_RegisterMenuItem(const char *path, const char *shortcut, void (*function)()) {
  CE_PROFILE_FUNCTION();
  if (path && function)
    s_Editor.MenuItems.push_back({path, Str(shortcut), function});
}

void Editor_RegisterToolbarButton(const char *label, const char *tooltip, void (*function)()) {
  CE_PROFILE_FUNCTION();
  if (label && function)
    s_Editor.ToolbarButtons.push_back({label, Str(tooltip), function});
}

void Editor_RegisterWindow(const char *title, void (*draw)()) {
  CE_PROFILE_FUNCTION();
  if (!title || !draw)
    return;
  // A reload re-registers it: keep it open if it was.
  for (auto &w : s_Editor.Windows)
    if (w.Title == title) {
      w.Draw = draw;
      return;
    }
  s_Editor.Windows.push_back({title, draw, false});
}

bool Editor_IsQuerying() { CE_PROFILE_FUNCTION(); return s_Editor.ContextLabel != nullptr; }

void Editor_ContextMenuLabel(const char *label) {
  CE_PROFILE_FUNCTION();
  if (s_Editor.ContextLabel)
    *s_Editor.ContextLabel = Str(label);
}

// ---------------------------------------------------------------------------- selection / undo

int32_t Editor_GetSelectionCount() {
  CE_PROFILE_FUNCTION();
  return s_Editor.Host.GetSelection ? (int32_t)s_Editor.Host.GetSelection().size() : 0;
}

uint64_t Editor_GetSelected(int32_t index) {
  CE_PROFILE_FUNCTION();
  if (!s_Editor.Host.GetSelection)
    return 0;
  const std::vector<UUID> selection = s_Editor.Host.GetSelection();
  if (selection.empty())
    return 0;
  if (index < 0) // the active one
    return selection.back().uuid();
  return index < (int32_t)selection.size() ? selection[index].uuid() : 0;
}

void Editor_SetSelection(const uint64_t *ids, int32_t count) {
  CE_PROFILE_FUNCTION();
  if (!s_Editor.Host.SetSelection)
    return;
  std::vector<UUID> selection;
  for (int32_t i = 0; ids && i < count; ++i)
    selection.emplace_back(ids[i]);
  s_Editor.Host.SetSelection(selection);
}

void Editor_RecordUndo(const char *label) {
  CE_PROFILE_FUNCTION();
  if (s_Editor.Host.RecordUndo)
    s_Editor.Host.RecordUndo(Str(label));
}

void Editor_PerformUndo(bool redo) {
  CE_PROFILE_FUNCTION();
  if (s_Editor.Host.PerformUndo)
    s_Editor.Host.PerformUndo(redo);
}

bool Editor_IsPlaying() { CE_PROFILE_FUNCTION(); return s_Editor.Host.IsPlaying && s_Editor.Host.IsPlaying(); }

bool Editor_SceneViewMouseOver() { CE_PROFILE_FUNCTION(); return s_Editor.Host.SceneViewMouseOver && s_Editor.Host.SceneViewMouseOver(); }

bool Editor_SceneViewMouseWorld(glm::vec3 *out) {
  CE_PROFILE_FUNCTION();
  glm::vec3 world;
  if (!out || !s_Editor.Host.SceneViewMouseWorld || !s_Editor.Host.SceneViewMouseWorld(world))
    return false;
  *out = world;
  return true;
}

// ---------------------------------------------------------------------------- gizmos

void Gizmos_SetColor(glm::vec4 *color) {
  CE_PROFILE_FUNCTION();
  if (color)
    s_Editor.GizmoColor = *color;
}

void Gizmos_DrawLine(glm::vec3 *from, glm::vec3 *to) {
  CE_PROFILE_FUNCTION();
  if (s_Editor.InGizmos && from && to)
    Renderer2D::DrawLine(*from, *to, s_Editor.GizmoColor, -1);
}

void Gizmos_DrawWireBox(glm::vec3 *center, glm::vec3 *size) {
  CE_PROFILE_FUNCTION();
  if (!s_Editor.InGizmos || !center || !size)
    return;
  const glm::vec3 h = *size * 0.5f, c = *center;
  glm::vec3 p[8];
  for (int i = 0; i < 8; ++i)
    p[i] = c + glm::vec3(i & 1 ? h.x : -h.x, i & 2 ? h.y : -h.y, i & 4 ? h.z : -h.z);
  static const int edges[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3}, {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
  const bool flat = size->z == 0.0f; // a 2D box: just its outline
  for (const auto &e : edges) {
    if (flat && (e[0] >= 4 || e[1] >= 4))
      continue;
    Renderer2D::DrawLine(p[e[0]], p[e[1]], s_Editor.GizmoColor, -1);
  }
}

void Gizmos_DrawWireCircle(glm::vec3 *center, float radius) {
  CE_PROFILE_FUNCTION();
  if (!s_Editor.InGizmos || !center)
    return;
  constexpr int kSegments = 48;
  glm::vec3 prev = *center + glm::vec3(radius, 0.0f, 0.0f);
  for (int i = 1; i <= kSegments; ++i) {
    const float a = (float)i / kSegments * 6.2831853f;
    const glm::vec3 next = *center + glm::vec3(std::cos(a) * radius, std::sin(a) * radius, 0.0f);
    Renderer2D::DrawLine(prev, next, s_Editor.GizmoColor, -1);
    prev = next;
  }
}

void Gizmos_DrawLabel(glm::vec3 *position, const char *text) {
  CE_PROFILE_FUNCTION();
  if (s_Editor.InGizmos && position && text)
    s_Editor.GizmoLabels.push_back({*position, s_Editor.GizmoColor, text});
}

// ---------------------------------------------------------------------------- handles

bool Handles_PositionHandle(const char *id, glm::vec3 *position) {
  CE_PROFILE_FUNCTION();
  if (!s_Editor.InHandles || !position || !InWindowAllowCollapsed())
    return false;
  const auto &vp = s_Editor.Viewport;
  glm::vec2 screen;
  if (!vp.WorldToScreen || !vp.WorldToScreen(*position, screen))
    return false;

  constexpr float kRadius = 7.0f;
  ImGui::PushID((int)(s_Editor.HandleOwner & 0x7fffffff));
  ImGui::PushID(id ? id : "handle");
  const ImVec2 backup = ImGui::GetCursorScreenPos();
  ImGui::SetCursorScreenPos(ImVec2(screen.x - kRadius, screen.y - kRadius));
  ImGui::InvisibleButton("##Handle", ImVec2(kRadius * 2.0f, kRadius * 2.0f));
  const bool hovered = ImGui::IsItemHovered(), active = ImGui::IsItemActive();
  ImGui::SetCursorScreenPos(backup);
  ImGui::Dummy({}); // a cursor move must be followed by an item
  ImGui::PopID();
  ImGui::PopID();

  bool moved = false;
  if (hovered || active)
    s_Editor.HandleActive = true; // hovered or held: the viewport mustn't pick through it
  if (active) {
    const ImVec2 mouse = ImGui::GetMousePos();
    glm::vec3 world;
    if (vp.ScreenToWorld && vp.ScreenToWorld({mouse.x, mouse.y}, *position, world) && world != *position) {
      *position = world;
      moved = true;
      vp.WorldToScreen(*position, screen);
    }
  }

  ImDrawList *dl = ImGui::GetWindowDrawList();
  const ImU32 fill = active ? IM_COL32(255, 200, 60, 255) : hovered ? IM_COL32(255, 230, 120, 255) : IM_COL32(250, 210, 70, 220);
  dl->AddCircleFilled(ImVec2(screen.x, screen.y), kRadius, fill, 16);
  dl->AddCircle(ImVec2(screen.x, screen.y), kRadius, IM_COL32(20, 20, 20, 200), 16, 1.5f);
  if (hovered && !active && id)
    ImGui::SetTooltip("%s", id);
  return moved;
}

} // namespace

// ------------------------------------------------------------------------------------------------

EditorScripting::Host &EditorScripting::GetHost() { CE_PROFILE_FUNCTION(); return s_Editor.Host; }

void EditorScripting::OnScriptsUnloading() {
  CE_PROFILE_FUNCTION();
  s_Editor.MenuItems.clear();
  s_Editor.ToolbarButtons.clear();
  for (auto &w : s_Editor.Windows)
    w.Draw = nullptr; // kept (with its open state) until the library registers it again
}

std::vector<EditorScripting::MenuItem> &EditorScripting::GetMenuItems() { CE_PROFILE_FUNCTION(); return s_Editor.MenuItems; }
std::vector<EditorScripting::ToolbarButton> &EditorScripting::GetToolbarButtons() { CE_PROFILE_FUNCTION(); return s_Editor.ToolbarButtons; }
void EditorScripting::PopLeftoverIDs() {
  for (; s_Editor.PushedIDs > 0; --s_Editor.PushedIDs)
    ImGui::PopID();
}

std::vector<EditorScripting::Window> &EditorScripting::GetWindows() { CE_PROFILE_FUNCTION(); return s_Editor.Windows; }

void EditorScripting::BeginFieldSettings(ScriptFieldSettings *target) { CE_PROFILE_FUNCTION(); s_Editor.FieldSettings = target; }
void EditorScripting::EndFieldSettings() { CE_PROFILE_FUNCTION(); s_Editor.FieldSettings = nullptr; }
void EditorScripting::BeginContextQuery(std::string *label) { CE_PROFILE_FUNCTION(); s_Editor.ContextLabel = label; }
void EditorScripting::EndContextQuery() { CE_PROFILE_FUNCTION(); s_Editor.ContextLabel = nullptr; }

void EditorScripting::BeginGizmos() {
  CE_PROFILE_FUNCTION();
  s_Editor.InGizmos = true;
  s_Editor.GizmoColor = glm::vec4(1.0f);
}

void EditorScripting::EndGizmos() {
  CE_PROFILE_FUNCTION();
  s_Editor.InGizmos = false;
  s_Editor.GizmoColor = glm::vec4(1.0f);
}

std::vector<EditorScripting::GizmoLabel> EditorScripting::TakeGizmoLabels() {
  CE_PROFILE_FUNCTION();
  std::vector<GizmoLabel> labels;
  labels.swap(s_Editor.GizmoLabels);
  return labels;
}

void EditorScripting::BeginHandles(const ViewportContext &viewport, uint64_t owner) {
  CE_PROFILE_FUNCTION();
  s_Editor.InHandles = true;
  s_Editor.Viewport = viewport;
  s_Editor.HandleOwner = owner;
}

void EditorScripting::EndHandles() {
  CE_PROFILE_FUNCTION();
  s_Editor.InHandles = false;
  s_Editor.HandleOwner = 0;
}

bool EditorScripting::IsHandleActive() {
  CE_PROFILE_FUNCTION();
  const bool active = s_Editor.HandleActive;
  s_Editor.HandleActive = false; // set again by the handle each frame it is held
  return active;
}

#define CE_ADD_EDITOR_CALL(Name) Capybara::Capybara::AddInternalCall(#Name, (void *)&Name)

void EditorScripting::RegisterInternalCalls() {
  CE_PROFILE_FUNCTION();
  CE_ADD_EDITOR_CALL(Editor_Label);
  CE_ADD_EDITOR_CALL(Editor_Header);
  CE_ADD_EDITOR_CALL(Editor_Separator);
  CE_ADD_EDITOR_CALL(Editor_Space);
  CE_ADD_EDITOR_CALL(Editor_SameLine);
  CE_ADD_EDITOR_CALL(Editor_HelpBox);
  CE_ADD_EDITOR_CALL(Editor_Button);
  CE_ADD_EDITOR_CALL(Editor_Toggle);
  CE_ADD_EDITOR_CALL(Editor_Float);
  CE_ADD_EDITOR_CALL(Editor_Slider);
  CE_ADD_EDITOR_CALL(Editor_Int);
  CE_ADD_EDITOR_CALL(Editor_Vector2);
  CE_ADD_EDITOR_CALL(Editor_Vector3);
  CE_ADD_EDITOR_CALL(Editor_Vector4);
  CE_ADD_EDITOR_CALL(Editor_Color);
  CE_ADD_EDITOR_CALL(Editor_TextField);
  CE_ADD_EDITOR_CALL(Editor_TextArea);
  CE_ADD_EDITOR_CALL(Editor_Dropdown);
  CE_ADD_EDITOR_CALL(Editor_ObjectField);
  CE_ADD_EDITOR_CALL(Editor_PrefabField);
  CE_ADD_EDITOR_CALL(Editor_BeginFoldout);
  CE_ADD_EDITOR_CALL(Editor_EndFoldout);
  CE_ADD_EDITOR_CALL(Editor_PushID);
  CE_ADD_EDITOR_CALL(Editor_PopID);
  CE_ADD_EDITOR_CALL(Editor_OpenWindow);
  CE_ADD_EDITOR_CALL(Editor_SetPackageSetting);
  CE_ADD_EDITOR_CALL(Editor_FieldSetting);
  CE_ADD_EDITOR_CALL(Editor_RegisterMenuItem);
  CE_ADD_EDITOR_CALL(Editor_RegisterToolbarButton);
  CE_ADD_EDITOR_CALL(Editor_RegisterWindow);
  CE_ADD_EDITOR_CALL(Editor_IsQuerying);
  CE_ADD_EDITOR_CALL(Editor_ContextMenuLabel);
  CE_ADD_EDITOR_CALL(Editor_GetSelectionCount);
  CE_ADD_EDITOR_CALL(Editor_GetSelected);
  CE_ADD_EDITOR_CALL(Editor_SetSelection);
  CE_ADD_EDITOR_CALL(Editor_RecordUndo);
  CE_ADD_EDITOR_CALL(Editor_PerformUndo);
  CE_ADD_EDITOR_CALL(Editor_IsPlaying);
  CE_ADD_EDITOR_CALL(Editor_SceneViewMouseOver);
  CE_ADD_EDITOR_CALL(Editor_SceneViewMouseWorld);
  CE_ADD_EDITOR_CALL(Gizmos_SetColor);
  CE_ADD_EDITOR_CALL(Gizmos_DrawLine);
  CE_ADD_EDITOR_CALL(Gizmos_DrawWireBox);
  CE_ADD_EDITOR_CALL(Gizmos_DrawWireCircle);
  CE_ADD_EDITOR_CALL(Gizmos_DrawLabel);
  CE_ADD_EDITOR_CALL(Handles_PositionHandle);
}

} // namespace CatEngine
