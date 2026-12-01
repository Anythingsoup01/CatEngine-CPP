#include "cepch.h" // IWYU pragma: keep
#include "CEImGui.h"
#include <charconv>
#include "CatEngine/Project/Project.h"
#include "CatEngine/AssetManager/AssetManager.h"
#include "CatEngine/Renderer/Texture.h"

#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

#include <glm/gtc/type_ptr.hpp>

namespace CatEngine {

namespace {

constexpr const char *kFloatFormat = "%g"; // 0.5, 10, 1.25: no trailing zeros
constexpr float kLabelGap = 6.0f;          // between the label column and the field

bool IsHiddenLabel(const std::string &label) { CE_PROFILE_FUNCTION(); return label.rfind("##", 0) == 0; }

bool Clamps(float min, float max) { CE_PROFILE_FUNCTION(); return min < max; }

// The label column of a row. Draws `label` trimmed to the column, makes the whole column a
// drag handle when `scrubbable`, and returns how far it was dragged this frame (pixels).
// Leaves the cursor at the start of the field.
float LabelColumn(const std::string &label, bool scrubbable, const char *tooltip = nullptr) {
  CE_PROFILE_FUNCTION();
  if (IsHiddenLabel(label)) {
    ImGui::SetNextItemWidth(-FLT_MIN);
    return 0.0f;
  }

  const float width = ImGuiDraw::LabelWidth();
  const float height = ImGui::GetFrameHeight();
  const ImVec2 pos = ImGui::GetCursorScreenPos();

  ImGui::InvisibleButton("##Label", ImVec2(std::max(width - kLabelGap, 1.0f), height));
  const bool hovered = ImGui::IsItemHovered();
  const bool active = ImGui::IsItemActive();
  if (scrubbable && (hovered || active))
    ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
  if (tooltip && hovered && !active)
    ImGui::SetTooltip("%s", tooltip);

  ImDrawList *dl = ImGui::GetWindowDrawList();
  const ImVec4 &color = (active || (scrubbable && hovered)) ? EditorTheme::Text : EditorTheme::TextLabel;
  ImGui::PushStyleColor(ImGuiCol_Text, color);
  const ImVec2 textMin(pos.x, pos.y + ImGui::GetStyle().FramePadding.y);
  const ImVec2 textMax(pos.x + width - kLabelGap, pos.y + height);
  ImGui::RenderTextEllipsis(dl, textMin, textMax, textMax.x, label.c_str(), nullptr, nullptr);
  ImGui::PopStyleColor();

  // Full label on hover when it didn't fit.
  if (!tooltip && hovered && !active && ImGui::CalcTextSize(label.c_str()).x > width - kLabelGap)
    ImGui::SetTooltip("%s", label.c_str());

  const float dragged = (scrubbable && active) ? ImGui::GetIO().MouseDelta.x : 0.0f;

  ImGui::SameLine(0.0f, 0.0f);
  ImGui::SetCursorScreenPos(ImVec2(pos.x + width, pos.y));
  ImGui::SetNextItemWidth(-FLT_MIN);
  return dragged;
}

// Scrubbing speed follows the drag step, with Shift for fine and Ctrl for coarse control.
float ScrubScale() {
  CE_PROFILE_FUNCTION();
  const ImGuiIO &io = ImGui::GetIO();
  return io.KeyShift ? 0.1f : (io.KeyCtrl ? 10.0f : 1.0f);
}

// The coloured X/Y/Z/W tag in front of a vector component. Draggable to scrub that component.
float AxisTag(const char *letter, const ImVec4 &color, float height) {
  CE_PROFILE_FUNCTION();
  const float width = ImGui::CalcTextSize(letter).x + 8.0f;
  const ImVec2 pos = ImGui::GetCursorScreenPos();
  ImGui::InvisibleButton("##Axis", ImVec2(width, height));
  const bool hovered = ImGui::IsItemHovered(), active = ImGui::IsItemActive();
  if (hovered || active)
    ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);

  ImVec4 fill = color;
  if (hovered || active) {
    fill.x = std::min(fill.x * 1.15f, 1.0f);
    fill.y = std::min(fill.y * 1.15f, 1.0f);
    fill.z = std::min(fill.z * 1.15f, 1.0f);
  }
  const float rounding = ImGui::GetStyle().FrameRounding;
  ImDrawList *dl = ImGui::GetWindowDrawList();
  dl->AddRectFilled(pos, ImVec2(pos.x + width, pos.y + height), ImGui::GetColorU32(fill), rounding,
                    ImDrawFlags_RoundCornersLeft);
  const ImVec2 ts = ImGui::CalcTextSize(letter);
  dl->AddText(ImVec2(pos.x + (width - ts.x) * 0.5f, pos.y + (height - ts.y) * 0.5f), IM_COL32(255, 255, 255, 235),
              letter);

  ImGui::SameLine(0.0f, 0.0f);
  return active ? ImGui::GetIO().MouseDelta.x : 0.0f;
}

template <int N>
bool VectorRow(const std::string &label, float *v, float step, float min, float max) {
  CE_PROFILE_FUNCTION();
  static const char *kLetters[4] = {"X", "Y", "Z", "W"};
  static const ImVec4 *kColors[4] = {&EditorTheme::AxisX, &EditorTheme::AxisY, &EditorTheme::AxisZ,
                                     &EditorTheme::AxisW};
  bool changed = false;
  ImGui::PushID(label.c_str());
  LabelColumn(label, false);

  const float spacing = 4.0f;
  const float avail = ImGui::GetContentRegionAvail().x;
  const float each = std::max((avail - spacing * (N - 1)) / N, 24.0f);
  const float height = ImGui::GetFrameHeight();

  for (int i = 0; i < N; ++i) {
    ImGui::PushID(i);
    if (i > 0)
      ImGui::SameLine(0.0f, spacing);
    const float startX = ImGui::GetCursorPosX();

    if (const float d = AxisTag(kLetters[i], *kColors[i], height); d != 0.0f) {
      v[i] += d * step * ScrubScale();
      if (Clamps(min, max))
        v[i] = std::clamp(v[i], min, max);
      changed = true;
    }
    // The field takes what's left of this component's share after the tag.
    ImGui::SetNextItemWidth(std::max(each - (ImGui::GetCursorPosX() - startX), 8.0f));
    if (ImGui::DragFloat("##v", &v[i], step, min, max, kFloatFormat))
      changed = true;
    ImGui::PopID();
  }
  ImGui::PopID();
  return changed;
}

bool ColorRow(const std::string &label, float *col, bool alpha) {
  CE_PROFILE_FUNCTION();
  bool changed = false;
  ImGui::PushID(label.c_str());
  LabelColumn(label, false);

  // A full-width swatch, like Unity's colour field. The checkerboard shows through on alpha.
  const ImVec4 current(col[0], col[1], col[2], alpha ? col[3] : 1.0f);
  const ImGuiColorEditFlags swatchFlags =
      (alpha ? ImGuiColorEditFlags_AlphaPreviewHalf : ImGuiColorEditFlags_NoAlpha) | ImGuiColorEditFlags_NoTooltip;
  ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
  if (ImGui::ColorButton("##Swatch", current, swatchFlags, ImVec2(ImGui::GetContentRegionAvail().x, ImGui::GetFrameHeight())))
    ImGui::OpenPopup("##Picker");
  ImGui::PopStyleVar();
  if (ImGui::IsItemHovered()) {
    if (alpha)
      ImGui::SetTooltip("R %.2f  G %.2f  B %.2f  A %.2f", col[0], col[1], col[2], col[3]);
    else
      ImGui::SetTooltip("R %.2f  G %.2f  B %.2f", col[0], col[1], col[2]);
  }

  // Dropping a colour from another field works like ImGui's own colour widgets.
  if (ImGui::BeginDragDropTarget()) {
    const char *type = alpha ? IMGUI_PAYLOAD_TYPE_COLOR_4F : IMGUI_PAYLOAD_TYPE_COLOR_3F;
    if (const ImGuiPayload *p = ImGui::AcceptDragDropPayload(type)) {
      std::memcpy(col, p->Data, sizeof(float) * (alpha ? 4 : 3));
      changed = true;
    }
    ImGui::EndDragDropTarget();
  }

  if (ImGui::BeginPopup("##Picker")) {
    const ImGuiColorEditFlags pickerFlags = ImGuiColorEditFlags_PickerHueBar | ImGuiColorEditFlags_DisplayRGB |
                                            ImGuiColorEditFlags_DisplayHex |
                                            (alpha ? ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreviewHalf
                                                   : ImGuiColorEditFlags_NoAlpha);
    ImGui::SetNextItemWidth(220.0f);
    changed |= alpha ? ImGui::ColorPicker4("##Picker", col, pickerFlags) : ImGui::ColorPicker3("##Picker", col, pickerFlags);
    ImGui::EndPopup();
  }
  ImGui::PopID();
  return changed;
}

} // namespace

// ---------------------------------------------------------------------------- layout

float ImGuiDraw::LabelWidth() {
  CE_PROFILE_FUNCTION();
  // About 40% of the row like Unity, but never so narrow labels vanish or so wide fields do.
  const float row = ImGui::GetContentRegionAvail().x;
  return std::clamp(row * 0.4f, 90.0f, 180.0f);
}

void ImGuiDraw::PropertyLabel(const std::string &label, const char *tooltip) {
  CE_PROFILE_FUNCTION();
  ImGui::PushID(label.c_str());
  LabelColumn(label, false, tooltip);
  ImGui::PopID();
}

// ---------------------------------------------------------------------------- colours

bool ImGuiDraw::ColorEdit4(const std::string &label, glm::vec4 &values) {
  CE_PROFILE_FUNCTION();
  return ColorRow(label, glm::value_ptr(values), true);
}

bool ImGuiDraw::ColorEdit3(const std::string &label, glm::vec3 &values) {
  CE_PROFILE_FUNCTION();
  return ColorRow(label, glm::value_ptr(values), false);
}

// ---------------------------------------------------------------------------- numbers

bool ImGuiDraw::Vec4(const std::string &label, glm::vec4 &values, float step, float min, float max) {
  CE_PROFILE_FUNCTION();
  return VectorRow<4>(label, glm::value_ptr(values), step, min, max);
}

bool ImGuiDraw::Vec3(const std::string &label, glm::vec3 &values, float step, float min, float max) {
  CE_PROFILE_FUNCTION();
  return VectorRow<3>(label, glm::value_ptr(values), step, min, max);
}

bool ImGuiDraw::Vec2(const std::string &label, glm::vec2 &values, float step, float min, float max) {
  CE_PROFILE_FUNCTION();
  return VectorRow<2>(label, glm::value_ptr(values), step, min, max);
}

bool ImGuiDraw::Vec1(const std::string &label, float &value, float step, float min, float max) {
  CE_PROFILE_FUNCTION();
  bool changed = false;
  ImGui::PushID(label.c_str());
  // Drag the label to scrub, like Unity.
  if (const float d = LabelColumn(label, true); d != 0.0f) {
    value += d * step * ScrubScale();
    if (Clamps(min, max))
      value = std::clamp(value, min, max);
    changed = true;
  }
  if (ImGui::DragFloat("##v", &value, step, min, max, kFloatFormat))
    changed = true;
  ImGui::PopID();
  return changed;
}

bool ImGuiDraw::Int1(const std::string &label, int &value, int step, int min, int max) {
  CE_PROFILE_FUNCTION();
  bool changed = false;
  ImGui::PushID(label.c_str());

  // Scrubbing accumulates fractions so a slow drag still moves an int.
  static float s_Remainder = 0.0f;
  if (const float d = LabelColumn(label, true); d != 0.0f) {
    s_Remainder += d * 0.25f * (float)std::max(step, 1) * ScrubScale();
    const int whole = (int)s_Remainder;
    s_Remainder -= (float)whole;
    if (whole != 0) {
      value += whole;
      if (min < max)
        value = std::clamp(value, min, max);
      changed = true;
    }
  }
  if (ImGui::DragInt("##v", &value, (float)step, min, max))
    changed = true;
  ImGui::PopID();
  return changed;
}

// ---------------------------------------------------------------------------- choices

bool ImGuiDraw::Combo(const std::string &label, int &selection, const std::vector<const char *> &list) {
  CE_PROFILE_FUNCTION();
  ImGui::PushID(label.c_str());
  LabelColumn(label, false);
  const bool changed = ImGui::Combo("##v", &selection, list.data(), (int)list.size(), 12);
  ImGui::PopID();
  return changed;
}

bool ImGuiDraw::Combo(const std::string &label, std::string &currString, const std::vector<std::string> &list) {
  CE_PROFILE_FUNCTION();
  bool changed = false;
  ImGui::PushID(label.c_str());
  LabelColumn(label, false);
  const char *preview = (currString.empty() || IsHiddenLabel(currString)) ? "None" : currString.c_str();
  if (ImGui::BeginCombo("##v", preview, ImGuiComboFlags_HeightLarge)) {
    for (const std::string &entry : list) {
      const bool selected = currString == entry;
      // "##..." entries are placeholders (e.g. an empty choice) and show as "None".
      const char *shown = IsHiddenLabel(entry) ? "None" : entry.c_str();
      ImGui::PushID(entry.c_str());
      if (ImGui::Selectable(shown, selected) && !selected) {
        currString = entry;
        changed = true; // only on an actual change (it used to report true while open)
      }
      if (selected)
        ImGui::SetItemDefaultFocus();
      ImGui::PopID();
    }
    ImGui::EndCombo();
  }
  ImGui::PopID();
  return changed;
}

bool ImGuiDraw::CheckBox(const std::string &label, bool &active) {
  CE_PROFILE_FUNCTION();
  ImGui::PushID(label.c_str());
  LabelColumn(label, false);
  const bool changed = ImGui::Checkbox("##v", &active);
  ImGui::PopID();
  return changed;
}

// ---------------------------------------------------------------------------- fields

void ImGuiDraw::DataField(const std::string &label, const std::string &componentName) {
  CE_PROFILE_FUNCTION();
  ImGui::PushID(label.c_str());
  LabelColumn(label, false);
  // Looks like a field (recessed, left-aligned), behaves like a button for drop targets.
  ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::Field);
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, EditorTheme::FieldHovered);
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, EditorTheme::FieldActive);
  ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.0f, 0.5f));
  ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
  const std::string shown = componentName.empty() ? "None" : componentName;
  ImGui::Button((shown + "##Field").c_str(), ImVec2(-FLT_MIN, 0.0f));
  ImGui::PopStyleVar(2);
  ImGui::PopStyleColor(3);
  ImGui::PopID();
}

bool ImGuiDraw::TextEdit(const std::string &label, std::string &text) {
  CE_PROFILE_FUNCTION();
  ImGui::PushID(label.c_str());
  LabelColumn(label, false);
  const bool changed = ImGui::InputText("##v", &text);
  ImGui::PopID();
  return changed;
}

bool ImGuiDraw::MultiLineTextEdit(const std::string &label, std::string &text, float height) {
  CE_PROFILE_FUNCTION();
  ImGui::PushID(label.c_str());
  LabelColumn(label, false);
  const bool changed = ImGui::InputTextMultiline("##v", &text, ImVec2(-FLT_MIN, height));
  ImGui::PopID();
  return changed;
}

// ---------------------------------------------------------------------------- read-only

void ImGuiDraw::StaticString(const std::string &label, const std::string &str) {
  CE_PROFILE_FUNCTION();
  ImGui::PushID(label.c_str());
  LabelColumn(label, false);

  // Read-only value: dimmed, trimmed to the row, full text on hover.
  const ImVec2 pos = ImGui::GetCursorScreenPos();
  const float width = ImGui::GetContentRegionAvail().x;
  const float height = ImGui::GetFrameHeight();
  ImGui::Dummy(ImVec2(width, height));
  const bool clipped = ImGui::CalcTextSize(str.c_str()).x > width;
  if (clipped && ImGui::IsItemHovered())
    ImGui::SetTooltip("%s", str.c_str());

  ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::TextDisabled);
  const ImVec2 textMin(pos.x, pos.y + ImGui::GetStyle().FramePadding.y);
  ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), textMin, ImVec2(pos.x + width, pos.y + height), pos.x + width,
                            str.c_str(), nullptr, nullptr);
  ImGui::PopStyleColor();
  ImGui::PopID();
}

void ImGuiDraw::StaticInt(const std::string &label, const int &i) { CE_PROFILE_FUNCTION(); StaticString(label, std::to_string(i)); }

// ---------------------------------------------------------------------------- icon buttons

namespace {
// The shared square: hit area, hover/press backdrop. Returns the clicked state and the rect.
bool IconSquare(const char *id, float size, const ImVec4 &hoverColor, const ImVec4 &activeColor, ImVec2 &min,
                ImVec2 &max) {
  CE_PROFILE_FUNCTION();
  if (size <= 0.0f)
    size = ImGui::GetFrameHeight();
  const bool clicked = ImGui::InvisibleButton(id, ImVec2(size, size));
  min = ImGui::GetItemRectMin();
  max = ImGui::GetItemRectMax();
  if (ImGui::IsItemHovered() || ImGui::IsItemActive())
    ImGui::GetWindowDrawList()->AddRectFilled(min, max, ImGui::GetColorU32(ImGui::IsItemActive() ? activeColor : hoverColor),
                                              ImGui::GetStyle().FrameRounding);
  return clicked;
}
} // namespace

bool ImGuiDraw::IconButton(const char *id, ImTextureID texture, float size, ImVec2 uv0, ImVec2 uv1, const ImVec4 &tint) {
  CE_PROFILE_FUNCTION();
  ImVec2 min, max;
  const bool clicked = IconSquare(id, size, EditorTheme::IconHovered, EditorTheme::IconActive, min, max);
  const float side = max.x - min.x;
  const float icon = std::min(side - 4.0f, ImGui::GetFontSize()); // inset, never bigger than the text
  const ImVec2 c((min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f);
  ImGui::GetWindowDrawList()->AddImage(texture, ImVec2(c.x - icon * 0.5f, c.y - icon * 0.5f),
                                       ImVec2(c.x + icon * 0.5f, c.y + icon * 0.5f), uv0, uv1,
                                       ImGui::GetColorU32(tint));
  return clicked;
}

bool ImGuiDraw::CloseButton(const char *id, float size) {
  CE_PROFILE_FUNCTION();
  ImVec2 min, max;
  const bool clicked = IconSquare(id, size, EditorTheme::DangerHovered, EditorTheme::DangerActive, min, max);
  const bool hot = ImGui::IsItemHovered() || ImGui::IsItemActive();
  // Same visual weight as the icons beside it: an x spanning about half the square.
  const float side = max.x - min.x;
  const float r = std::min(side - 4.0f, ImGui::GetFontSize()) * 0.28f;
  const ImVec2 c((min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f);
  const ImU32 col = ImGui::GetColorU32(hot ? EditorTheme::Text : EditorTheme::TextLabel);
  ImDrawList *dl = ImGui::GetWindowDrawList();
  dl->AddLine(ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r), col, 1.6f);
  dl->AddLine(ImVec2(c.x - r, c.y + r), ImVec2(c.x + r, c.y - r), col, 1.6f);
  return clicked;
}

bool ImGuiDraw::TextureSlot(const char *label, const char *tooltip, AssetHandle &handle) {
  auto am = Project::GetActive()->GetEditorAssetManager();
  bool changed = false;
  ImGui::PushID(label);
  ImGuiDraw::PropertyLabel(label, tooltip);
  const bool valid = handle && am->IsAssetHandleValid(handle) && am->GetAssetType(handle) == AssetType::Texture2D;
  Ref<Texture2D> texture = valid ? AssetManager::GetAsset<Texture2D>(handle) : nullptr;
  const float side = ImGui::GetFrameHeight() * 1.6f;
  ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::Field);
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(1.0f, 1.0f));
  bool open;
  if (texture)
    open = ImGui::ImageButton("##Thumb", (ImTextureID)(uint64_t)texture->GetImGuiTextureID(), ImVec2(side, side), ImVec2(0, 1), ImVec2(1, 0));
  else
    open = ImGui::Button("##Thumb", ImVec2(side + 2.0f, side + 2.0f));
  ImGui::PopStyleVar();
  ImGui::PopStyleColor();
  if (open)
    ImGui::OpenPopup("##PickMap");
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
    ImGui::SetTooltip("Click to pick a texture, or drop one from the Assets panel");
  if (ImGui::BeginDragDropTarget()) {
    if (const ImGuiPayload *p = ImGui::AcceptDragDropPayload("ASSET_BROWSER_ITEM")) {
      const char *raw = static_cast<const char *>(p->Data);
      size_t len = (size_t)p->DataSize;
      if (len > 0 && raw[len - 1] == '\0')
        --len;
      uint64_t parsed = 0;
      if (std::from_chars(raw, raw + len, parsed).ec == std::errc() && am->IsAssetHandleValid(parsed) &&
          am->GetAssetType(parsed) == AssetType::Texture2D) {
        handle = parsed;
        changed = true;
      }
    }
    ImGui::EndDragDropTarget();
  }
  ImGui::SameLine();
  ImGui::BeginGroup();
  ImGui::AlignTextToFramePadding();
  if (valid)
    ImGui::TextUnformatted(am->GetMetaData(handle).AssetName.c_str());
  else
    ImGui::TextDisabled(handle ? "Missing" : "None");
  if (handle) {
    if (ImGui::SmallButton("Clear")) {
      handle = 0;
      changed = true;
    }
  }
  ImGui::EndGroup();

  if (ImGui::BeginPopup("##PickMap")) {
    if (ImGui::Selectable("None", handle == 0)) {
      handle = 0;
      changed = true;
    }
    std::vector<std::pair<std::string, AssetHandle>> textures;
    for (const auto &[h, meta] : am->GetAssetRegistry())
      if (meta.Type == AssetType::Texture2D)
        textures.emplace_back(meta.AssetName, h);
    std::sort(textures.begin(), textures.end());
    if (!textures.empty())
      ImGui::Separator();
    for (const auto &[name, h] : textures) {
      ImGui::PushID((int)(uint64_t)h);
      if (ImGui::Selectable(name.c_str(), handle == h)) {
        handle = h;
        changed = true;
      }
      ImGui::PopID();
    }
    ImGui::EndPopup();
  }
  ImGui::PopID();
  return changed;
}


bool ImGuiDraw::LayerMask(const char *id, uint32_t &mask, const std::string *names, int count) {
  uint32_t used = 0;
  for (int i = 0; i < count && i < 32; ++i)
    if (!names[i].empty())
      used |= 1u << i;
  const uint32_t shown = mask & used;
  std::string preview;
  if (shown == used)
    preview = "Everything";
  else if (shown == 0)
    preview = "Nothing";
  else if ((shown & (shown - 1)) == 0) {
    for (int i = 0; i < count; ++i)
      if (shown == (1u << i))
        preview = names[i];
  } else {
    preview = "Mixed";
  }
  bool changed = false;
  ImGui::PushID(id);
  ImGui::SetNextItemWidth(-FLT_MIN);
  if (ImGui::BeginCombo("##Mask", preview.c_str())) {
    if (ImGui::Selectable("Everything", false, ImGuiSelectableFlags_NoAutoClosePopups)) {
      mask = 0xFFFFFFFFu;
      changed = true;
    }
    if (ImGui::Selectable("Nothing", false, ImGuiSelectableFlags_NoAutoClosePopups)) {
      mask = 0;
      changed = true;
    }
    ImGui::Separator();
    for (int i = 0; i < count && i < 32; ++i) {
      if (names[i].empty())
        continue;
      bool on = (mask >> i) & 1u;
      ImGui::PushID(i);
      if (ImGui::Checkbox(names[i].c_str(), &on)) {
        mask = on ? mask | (1u << i) : mask & ~(1u << i);
        changed = true;
      }
      ImGui::PopID();
    }
    ImGui::EndCombo();
  }
  ImGui::PopID();
  return changed;
}

} // namespace CatEngine
