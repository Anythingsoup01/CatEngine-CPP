#pragma once

#include "CatEngine/AssetManager/Asset.h"

#include <glm/glm.hpp>

#include <string>
#include <vector>

namespace CatEngine {

// A button that opens a list of options. The open list is drawn above all other UI and is
// runtime-only state (kept by the EventSystem), so nothing about it is saved. The caption is
// an optional Text child, given as a path relative to this entity, kept showing the chosen
// option.
struct DropdownComponent {
  std::vector<std::string> Options{"Option A", "Option B", "Option C"};
  int32_t Value = 0;

  std::string CaptionPath = "Label";

  // The option list
  float ItemHeight = 32.0f;   // canvas units
  float FontSize = 20.0f;     // canvas units
  float TextPadding = 10.0f;  // canvas units, left of each option's text
  AssetHandle Font = 0;       // 0 = default font
  glm::vec4 ListColor{1.0f, 1.0f, 1.0f, 1.0f};
  glm::vec4 ItemHighlightColor{0.80f, 0.86f, 1.0f, 1.0f};
  glm::vec4 ItemSelectedColor{0.90f, 0.90f, 0.90f, 1.0f};
  glm::vec4 TextColor{0.2f, 0.2f, 0.2f, 1.0f};

  bool EditDirty = false;
  bool PrefabDirty = false;

  bool HasValidValue() const { return Value >= 0 && Value < (int32_t)Options.size(); }
};

} // namespace CatEngine
