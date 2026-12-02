#pragma once

// CatEngine::Editor: scripts extending the editor, like Unity's UnityEditor.
//
// Inspector
//   CE_FIELD(m_Notes, Editor::TextArea(4));           // per-field settings, inside the class
//   CE_FIELD(m_Speed, Editor::Range(0, 10), Editor::Tooltip("units per second"));
//   void OnInspectorGUI() { if (Editor::Button("Reset")) m_Speed = 2; }   // drawn under the fields
//
// Scene view
//   void OnDrawGizmos()          { Gizmos::DrawWireBox(...); }  // every frame, every object
//   void OnDrawGizmosSelected()  { Gizmos::DrawRay(...); }      // only while selected
//   void OnSceneGUI()            { Handles::PositionHandle("target", m_Target); }  // selected
//
// Edit mode
//   void OnEditorUpdate(float dt) { ... }                        // every editor frame
//
// Menus, toolbar, windows (at namespace scope in a .cpp, after the function they call)
//   CE_MENU_ITEM("Tools/Spawn Enemy", "Ctrl+Shift+E", SpawnEnemy);
//   CE_TOOLBAR_BUTTON("Spawn", "Spawn an enemy at the origin", SpawnEnemy);
//   CE_EDITOR_WINDOW("Level Tools", DrawLevelTools);
//
// Component menu (the ... in the component's header), inside the class
//   CE_CONTEXT_MENU(ResetPath, "Reset Path");
//
// Field changes made by script code are written back to the inspector's values and can be
// undone like any other edit. All of this does nothing outside the editor.

#include "CatScriptCore/Asset/Prefab.h"
#include "CatScriptCore/InternalCalls/InternalCalls.h"
#include "CatScriptCore/Scene/Component/Object.h"
#include "CatScriptCore/Types/Vector.h"

#include <cstdint>
#include <initializer_list>
#include <string>
#include <vector>

namespace CatEngine::Editor {

// ------------------------------------------------------------------------------- field settings

struct FieldSetting {
  int32_t Kind = 0;
  float A = 0.0f, B = 0.0f;
  const char *Text = nullptr;
};

// Strings: a multi-line box this many lines tall.
inline FieldSetting TextArea(int32_t lines = 3) { return {1, (float)lines}; }
// Numbers: a slider between min and max.
inline FieldSetting Range(float min, float max) { return {2, min, max}; }
// Shown when hovering the field's label.
inline FieldSetting Tooltip(const char *text) { return {3, 0, 0, text}; }
// A bold heading above the field.
inline FieldSetting Header(const char *text) { return {4, 0, 0, text}; }
// Empty space above the field, in pixels.
inline FieldSetting Space(float pixels = 8.0f) { return {5, pixels}; }
// Shown but not editable.
inline FieldSetting ReadOnly() { return {6}; }
// Not shown in the inspector (still saved).
inline FieldSetting Hide() { return {7}; }
// Shown under this name instead of the variable's.
inline FieldSetting DisplayName(const char *name) { return {8, 0, 0, name}; }
// Strings: at most this many characters can be typed in.
inline FieldSetting MaxLength(int32_t characters) { return {9, (float)characters}; }
// int32_t fields: a dropdown of these options ("None|Above|Below"), the int being the chosen
// one's index (cast it to an enum of your own in that order).
inline FieldSetting Options(const char *optionsSeparatedByBars) { return {10, 0, 0, optionsSeparatedByBars}; }

namespace Detail {
inline void ApplyFieldSettings(std::initializer_list<FieldSetting> settings) {
  if (!Editor_FieldSetting)
    return;
  for (const FieldSetting &s : settings)
    Editor_FieldSetting(s.Kind, s.A, s.B, s.Text);
}

// Runs a registration when the script library loads.
struct Registrar {
  explicit Registrar(void (*registration)()) { registration(); }
};
} // namespace Detail

// ------------------------------------------------------------------------------- widgets
// For OnInspectorGUI and editor windows. Each returns true when the user changed the value.

inline void Label(const std::string &text) {
  if (Editor_Label)
    Editor_Label(text.c_str());
}
inline void Heading(const std::string &text) {
  if (Editor_Header)
    Editor_Header(text.c_str());
}
inline void Separator() {
  if (Editor_Separator)
    Editor_Separator();
}
inline void Spacing(float pixels = 8.0f) {
  if (Editor_Space)
    Editor_Space(pixels);
}
// The next widget goes on the same line as the last.
inline void SameLine() {
  if (Editor_SameLine)
    Editor_SameLine();
}

enum class MessageType : int32_t { Info = 0, Warning = 1, Error = 2 };
inline void HelpBox(const std::string &text, MessageType type = MessageType::Info) {
  if (Editor_HelpBox)
    Editor_HelpBox(text.c_str(), (int32_t)type);
}

inline bool Button(const std::string &label) { return Editor_Button && Editor_Button(label.c_str()); }
inline bool Toggle(const std::string &label, bool &value) { return Editor_Toggle && Editor_Toggle(label.c_str(), &value); }
inline bool Float(const std::string &label, float &value, float speed = 0.1f) {
  return Editor_Float && Editor_Float(label.c_str(), &value, speed);
}
inline bool Slider(const std::string &label, float &value, float min, float max) {
  return Editor_Slider && Editor_Slider(label.c_str(), &value, min, max);
}
inline bool Int(const std::string &label, int32_t &value) { return Editor_Int && Editor_Int(label.c_str(), &value); }
inline bool Vector(const std::string &label, Vector2 &value) {
  return Editor_Vector2 && Editor_Vector2(label.c_str(), &value);
}
inline bool Vector(const std::string &label, Vector3 &value) {
  return Editor_Vector3 && Editor_Vector3(label.c_str(), &value);
}
inline bool Vector(const std::string &label, Vector4 &value) {
  return Editor_Vector4 && Editor_Vector4(label.c_str(), &value);
}
inline bool Color(const std::string &label, Vector4 &value) {
  return Editor_Color && Editor_Color(label.c_str(), &value);
}
inline bool TextField(const std::string &label, std::string &value) {
  return Editor_TextField && Editor_TextField(label.c_str(), &value);
}
inline bool TextArea(const std::string &label, std::string &value, int32_t lines = 4) {
  return Editor_TextArea && Editor_TextArea(label.c_str(), &value, lines);
}
inline bool Dropdown(const std::string &label, int32_t &index, const std::vector<std::string> &options) {
  if (!Editor_Dropdown)
    return false;
  std::vector<const char *> items;
  items.reserve(options.size());
  for (const std::string &option : options)
    items.push_back(option.c_str());
  return Editor_Dropdown(label.c_str(), &index, items.data(), (int32_t)items.size());
}
// A slot an object can be dragged into from the Hierarchy.
inline bool ObjectField(const std::string &label, Object &object) {
  if (!Editor_ObjectField)
    return false;
  uint64_t id = (uint64_t)object;
  if (!Editor_ObjectField(label.c_str(), &id))
    return false;
  object = Object(id);
  return true;
}
// A slot a prefab can be dragged into from the Asset Browser.
inline bool PrefabField(const std::string &label, Prefab &prefab) {
  if (!Editor_PrefabField)
    return false;
  uint64_t id = prefab.GetAssetID();
  if (!Editor_PrefabField(label.c_str(), &id))
    return false;
  prefab = Prefab(id);
  return true;
}
// A collapsible section: draw its contents and call EndFoldout() only when this returns true.
inline bool BeginFoldout(const std::string &label) { return Editor_BeginFoldout && Editor_BeginFoldout(label.c_str()); }
inline void EndFoldout() {
  if (Editor_EndFoldout)
    Editor_EndFoldout();
}

// Widgets drawn in a loop (one row per item) share labels: put each row inside PushID / PopID
// with something unique to it.
inline void PushID(const std::string &id) {
  if (Editor_PushID)
    Editor_PushID(id.c_str());
}
inline void PopID() {
  if (Editor_PopID)
    Editor_PopID();
}

// Shows a CE_EDITOR_WINDOW by its title (from a CE_MENU_ITEM, say).
inline void OpenWindow(const std::string &title) {
  if (Editor_OpenWindow)
    Editor_OpenWindow(title.c_str());
}

// Sets what the project chose for a package's setting (Application::GetPackageSetting reads it;
// saved in the .catproj). A setting the package.yaml doesn't declare isn't shown in Settings:
// a package's own editor windows can keep their data this way.
inline void SetPackageSetting(const std::string &package, const std::string &name, const std::string &value) {
  if (Editor_SetPackageSetting)
    Editor_SetPackageSetting(package.c_str(), name.c_str(), value.c_str());
}

// True while the game is running in the editor (play mode).
inline bool IsPlaying() { return Editor_IsPlaying && Editor_IsPlaying(); }

// ------------------------------------------------------------------------------- scene view

namespace SceneView {
// Is the cursor over the scene view?
inline bool IsMouseOver() { return Editor_SceneViewMouseOver && Editor_SceneViewMouseOver(); }
// The point under the cursor on the scene view's grid (the XY plane in 2D, XZ in 3D). False when
// the cursor isn't over the scene view (out is left as it was).
inline bool GetMouseWorldPosition(Vector3 &out) {
  return Editor_SceneViewMouseWorld && Editor_SceneViewMouseWorld(&out);
}
} // namespace SceneView

// ------------------------------------------------------------------------------- selection

namespace Selection {
inline std::vector<Object> Get() {
  std::vector<Object> objects;
  if (!Editor_GetSelectionCount)
    return objects;
  const int32_t count = Editor_GetSelectionCount();
  for (int32_t i = 0; i < count; ++i)
    objects.emplace_back(Editor_GetSelected(i));
  return objects;
}
// The selected object the inspector shows (the last one clicked).
inline Object Active() {
  return Editor_GetSelectionCount && Editor_GetSelectionCount() > 0 ? Object(Editor_GetSelected(-1)) : Object();
}
inline void Set(const std::vector<Object> &objects) {
  if (!Editor_SetSelection)
    return;
  std::vector<uint64_t> ids;
  for (const Object &object : objects)
    ids.push_back((uint64_t)object);
  Editor_SetSelection(ids.data(), (int32_t)ids.size());
}
inline void Set(const Object &object) { Set(std::vector<Object>{object}); }
} // namespace Selection

// ------------------------------------------------------------------------------- undo

namespace Undo {
// Names the change the script is about to make (or just made) as one undo step, e.g. "Spawn
// Enemy". Script changes are recorded either way; this gives the step its name.
inline void Record(const std::string &label) {
  if (Editor_RecordUndo)
    Editor_RecordUndo(label.c_str());
}
inline void PerformUndo() {
  if (Editor_PerformUndo)
    Editor_PerformUndo(false);
}
inline void PerformRedo() {
  if (Editor_PerformUndo)
    Editor_PerformUndo(true);
}
} // namespace Undo

} // namespace CatEngine::Editor

// ------------------------------------------------------------------------------- gizmos

namespace CatEngine::Gizmos {

// For the drawing calls after it (until OnDrawGizmos returns).
inline void SetColor(const Vector4 &color) {
  if (Gizmos_SetColor) {
    Vector4 c = color;
    Gizmos_SetColor(&c);
  }
}
inline void DrawLine(const Vector3 &from, const Vector3 &to) {
  if (Gizmos_DrawLine) {
    Vector3 a = from, b = to;
    Gizmos_DrawLine(&a, &b);
  }
}
// From origin along direction (its length is the ray's length).
inline void DrawRay(const Vector3 &origin, const Vector3 &direction) {
  DrawLine(origin, Vector3(origin.X + direction.X, origin.Y + direction.Y, origin.Z + direction.Z));
}
inline void DrawWireBox(const Vector3 &center, const Vector3 &size) {
  if (Gizmos_DrawWireBox) {
    Vector3 c = center, s = size;
    Gizmos_DrawWireBox(&c, &s);
  }
}
// Around the Z axis (the 2D plane).
inline void DrawWireCircle(const Vector3 &center, float radius) {
  if (Gizmos_DrawWireCircle) {
    Vector3 c = center;
    Gizmos_DrawWireCircle(&c, radius);
  }
}
// Text at a point in the world, facing the camera.
inline void DrawLabel(const Vector3 &position, const std::string &text) {
  if (Gizmos_DrawLabel) {
    Vector3 p = position;
    Gizmos_DrawLabel(&p, text.c_str());
  }
}

} // namespace CatEngine::Gizmos

// ------------------------------------------------------------------------------- handles

namespace CatEngine::Handles {

// A draggable point in the scene view (from OnSceneGUI). Returns true while it moves `position`.
// `id` tells several handles apart.
inline bool PositionHandle(const std::string &id, Vector3 &position) {
  return Handles_PositionHandle && Handles_PositionHandle(id.c_str(), &position);
}

} // namespace CatEngine::Handles

// ------------------------------------------------------------------------------- macros

#define CE_EDITOR_CONCAT_INNER(a, b) a##b
#define CE_EDITOR_CONCAT(a, b) CE_EDITOR_CONCAT_INNER(a, b)

// Inside a script class: settings for one of its fields (see the FieldSetting functions above).
#define CE_FIELD(Field, ...)                                                                       \
  __attribute__((used)) void CE_FieldSettings_##Field() const {                                    \
    ::CatEngine::Editor::Detail::ApplyFieldSettings({__VA_ARGS__});                                \
  }

// Inside a script class: an entry in the component's header menu that calls Method().
#define CE_CONTEXT_MENU(Method, Label)                                                             \
  __attribute__((used)) void CE_ContextMenu_##Method() {                                           \
    if (Editor_IsQuerying && Editor_IsQuerying()) {                                                \
      Editor_ContextMenuLabel(Label);                                                              \
      return;                                                                                      \
    }                                                                                              \
    Method();                                                                                      \
  }

// At namespace scope in a .cpp: a menu bar item ("Tools/Do Thing"; the first part is the menu)
// with an optional shortcut ("Ctrl+Shift+D", "" for none), calling Function().
#define CE_MENU_ITEM(Path, Shortcut, Function)                                                     \
  static const ::CatEngine::Editor::Detail::Registrar CE_EDITOR_CONCAT(CeMenuItem, __LINE__)(     \
      +[] {                                                                                        \
        if (Editor_RegisterMenuItem)                                                               \
          Editor_RegisterMenuItem(Path, Shortcut, +[] { Function(); });                            \
      })

// At namespace scope in a .cpp: a button in the editor toolbar calling Function().
#define CE_TOOLBAR_BUTTON(Label, Tooltip, Function)                                                \
  static const ::CatEngine::Editor::Detail::Registrar CE_EDITOR_CONCAT(CeToolbarButton, __LINE__)( \
      +[] {                                                                                        \
        if (Editor_RegisterToolbarButton)                                                          \
          Editor_RegisterToolbarButton(Label, Tooltip, +[] { Function(); });                       \
      })

// At namespace scope in a .cpp: a dockable editor window (listed under Window) whose contents
// Function() draws every frame with the widgets above.
#define CE_EDITOR_WINDOW(Title, Function)                                                          \
  static const ::CatEngine::Editor::Detail::Registrar CE_EDITOR_CONCAT(CeEditorWindow, __LINE__)(  \
      +[] {                                                                                        \
        if (Editor_RegisterWindow)                                                                 \
          Editor_RegisterWindow(Title, +[] { Function(); });                                       \
      })
