#pragma once


#include "CatEngine/AssetManager/Asset.h"

#include <glm/glm.hpp>
#include <imgui.h>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// Editor palette. One place for every colour the editor uses: the ImGui theme (ImGuiLayer)
// is built from these, and so are the widgets below and the panels that draw custom chrome.
// Dark, Unity-2022-like: recessed fields, flat buttons, a single blue accent.
// ---------------------------------------------------------------------------------------------
namespace EditorTheme {

inline constexpr ImVec4 Rgb(int r, int g, int b, float a = 1.0f) {
  return ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, a);
}

// Surfaces, darkest to lightest
inline constexpr ImVec4 BgDeep         = Rgb(25, 25, 26);   // tab bars, menu bar, letterboxing
inline constexpr ImVec4 Bg             = Rgb(40, 40, 42);   // window / panel body
inline constexpr ImVec4 BgRaised       = Rgb(48, 48, 51);   // popups, toolbars
inline constexpr ImVec4 Border         = Rgb(20, 20, 21);
inline constexpr ImVec4 BorderLight    = Rgb(58, 58, 62);

// Input fields (recessed below the panel)
inline constexpr ImVec4 Field          = Rgb(30, 30, 32);
inline constexpr ImVec4 FieldHovered   = Rgb(36, 36, 39);
inline constexpr ImVec4 FieldActive    = Rgb(27, 27, 29);

// Buttons (raised above the panel)
inline constexpr ImVec4 Button         = Rgb(64, 64, 68);
inline constexpr ImVec4 ButtonHovered  = Rgb(78, 78, 83);
inline constexpr ImVec4 ButtonActive   = Rgb(54, 54, 58);
inline constexpr ImVec4 IconHovered    = Rgb(255, 255, 255, 0.10f); // transparent icon buttons
inline constexpr ImVec4 IconActive     = Rgb(255, 255, 255, 0.16f);

// Component / foldout headers
inline constexpr ImVec4 Header         = Rgb(52, 52, 56);
inline constexpr ImVec4 HeaderHovered  = Rgb(62, 62, 67);
inline constexpr ImVec4 HeaderActive   = Rgb(57, 57, 61);
inline constexpr ImVec4 SubHeader      = Rgb(46, 46, 50);   // nested lists (event lists...)

// Accent (selection, focus, active tab line, sliders)
inline constexpr ImVec4 Accent         = Rgb(58, 121, 187);
inline constexpr ImVec4 AccentHovered  = Rgb(74, 139, 208);
inline constexpr ImVec4 AccentActive   = Rgb(48, 104, 163);
inline constexpr ImVec4 Selection      = Rgb(44, 93, 135);
inline constexpr ImVec4 SelectionDim   = Rgb(70, 74, 82);   // selected but the window isn't focused

// Text
inline constexpr ImVec4 Text           = Rgb(212, 212, 214);
inline constexpr ImVec4 TextLabel      = Rgb(178, 178, 182); // property labels, a step under values
inline constexpr ImVec4 TextDisabled   = Rgb(122, 122, 128);
inline constexpr ImVec4 TextMuted      = Rgb(160, 166, 176); // secondary info (hierarchy hints...)

// Status
inline constexpr ImVec4 Warning        = Rgb(240, 180, 60);
inline constexpr ImVec4 Error          = Rgb(235, 100, 100);
inline constexpr ImVec4 PrefabTint     = Rgb(110, 170, 240); // prefab instances in the hierarchy
inline constexpr ImVec4 Success        = Rgb(120, 200, 120); // console info
inline constexpr ImVec4 Critical       = Rgb(200, 60, 60);   // console critical
inline constexpr ImVec4 DropValid      = Rgb(52, 120, 72, 0.85f); // a field that will accept the drag
inline constexpr ImVec4 DangerHovered  = Rgb(150, 52, 58, 0.85f); // close/delete icon buttons
inline constexpr ImVec4 DangerActive   = Rgb(180, 58, 66);

// Vector component tags: X / Y / Z / W
inline constexpr ImVec4 AxisX          = Rgb(205, 72, 72);
inline constexpr ImVec4 AxisY          = Rgb(108, 170, 60);
inline constexpr ImVec4 AxisZ          = Rgb(64, 120, 214);
inline constexpr ImVec4 AxisW          = Rgb(128, 128, 136);

} // namespace EditorTheme

// ---------------------------------------------------------------------------------------------
// Inspector widgets. Every property is one row: a label column on the left and a field that
// fills the rest, the same width on every row (Unity's labelWidth). Numeric labels can be
// dragged left/right to scrub the value, as in Unity; vector fields get coloured X/Y/Z tags
// that scrub their own component. All functions return true when the value changed.
// ---------------------------------------------------------------------------------------------
class ImGuiDraw {
public:
  // ---- Layout ----
  // Width of the label column for the current window (a share of the row, clamped).
  static float LabelWidth();
  // Draws a property label and leaves the cursor where the field goes, with the next item's
  // width set to fill the row. For custom rows that should line up with the built-in ones.
  static void PropertyLabel(const std::string &label, const char *tooltip = nullptr);
  // A texture asset slot: its thumbnail (click to pick, or drop a texture from the Assets panel),
  // its name, and Clear. True when it changed.
  static bool TextureSlot(const char *label, const char *tooltip, AssetHandle &handle);
  // A bit mask over named slots (empty names are unused): "Everything", "Nothing", one name, or
  // "Mixed", with a checkbox list. True when it changed.
  static bool LayerMask(const char *id, uint32_t &mask, const std::string *names, int count);

  // ---- Colours ----
  static bool ColorEdit4(const std::string &label, glm::vec4 &values);
  static bool ColorEdit3(const std::string &label, glm::vec3 &values);

  // ---- Numbers ---- (min == max means unclamped, as in ImGui)
  static bool Vec4(const std::string &label, glm::vec4 &values, float step = 1.0f, float Min = 0.0f, float Max = 0.0f);
  static bool Vec3(const std::string &label, glm::vec3 &values, float step = 1.0f, float Min = 0.0f, float Max = 0.0f);
  static bool Vec2(const std::string &label, glm::vec2 &values, float step = 1.0f, float Min = 0.0f, float Max = 0.0f);
  static bool Vec1(const std::string &label, float &value, float step = 1.0f, float Min = 0.0f, float Max = 0.0f);
  static bool Int1(const std::string &label, int &value, int step = 1, int min = 0, int max = 0);

  // ---- Choices ----
  static bool Combo(const std::string &label, int &selection, const std::vector<const char *> &list);
  static bool Combo(const std::string &label, std::string &currString, const std::vector<std::string> &list);
  static bool CheckBox(const std::string &label, bool &active);

  // ---- Fields ----
  // An object-field-looking slot showing `componentName`. It is the last item, so callers can
  // attach drag-and-drop targets and tooltips to it.
  static void DataField(const std::string &label, const std::string &componentName);
  // Text fields report every change (they used to only on Enter, which a multi-line field
  // never sends).
  static bool TextEdit(const std::string &label, std::string &text);
  static bool MultiLineTextEdit(const std::string &label, std::string &text, float height);

  // ---- Icon buttons ----
  // Square, the height of a row (GetFrameHeight), never grown by FramePadding the way
  // ImageButton is. The image is inset to the font size, with a soft backdrop on hover.
  // `uv0/uv1` default to the engine's V-up textures. `size` <= 0 uses the row height.
  static bool IconButton(const char *id, ImTextureID texture, float size = 0.0f, ImVec2 uv0 = {0, 1},
                         ImVec2 uv1 = {1, 0}, const ImVec4 &tint = {1, 1, 1, 1});
  // The same square with a drawn x, for closing/removing. Hover is red.
  static bool CloseButton(const char *id, float size = 0.0f);

  // ---- Read-only ----
  static void StaticString(const std::string &label, const std::string &str);
  static void StaticInt(const std::string &label, const int &i);
};

} // namespace CatEngine
