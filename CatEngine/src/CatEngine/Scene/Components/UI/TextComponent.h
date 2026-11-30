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

  // Best fit: ignore FontSize and use the largest size in [MinFontSize, MaxFontSize] at which
  // the text fits inside the RectTransform (no overflow, and with Wrap on, no split words).
  bool AutoSize = false;
  float MinFontSize = 10.0f;     // canvas units
  float MaxFontSize = 72.0f;     // canvas units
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
