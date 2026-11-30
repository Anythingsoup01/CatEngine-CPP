#pragma once

#include "CatEngine/AssetManager/Asset.h"
#include "CatEngine/AssetManager/Assets/Fonts/TextLayout.h"

#include <glm/glm.hpp>

namespace CatEngine {

// Text drawn inside the entity's RectTransform.
struct TextComponent {
  std::string Text = "New Text";
  AssetHandle Font = 0;          // 0 = the engine's default font
  float FontSize = 24.0f;        // canvas units, scaled by the canvas
  glm::vec4 Color{0.2f, 0.2f, 0.2f, 1.0f};

  TextAlignment Alignment = TextAlignment::Left;
  TextVerticalAlignment VerticalAlignment = TextVerticalAlignment::Top;
  bool Wrap = true;
  float LineSpacing = 1.0f;      // multiplier on the font's line height
  float CharacterSpacing = 0.0f; // canvas units

  // Off by default so a label on a button doesn't eat the button's clicks.
  bool RaycastTarget = false;

  bool EditDirty = false;
  bool PrefabDirty = false;
};

} // namespace CatEngine
