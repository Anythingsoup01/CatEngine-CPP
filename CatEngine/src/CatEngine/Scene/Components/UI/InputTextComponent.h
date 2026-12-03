#pragma once

#include "CatEngine/AssetManager/Asset.h"
#include "CatEngine/AssetManager/Assets/Fonts/TextLayout.h"
#include "UIEvents.h"

#include <glm/glm.hpp>


namespace CatEngine {

// When an Input Text's OnValueChanged runs: as the text is typed, or once Return is pressed.
enum class UIInputTextUpdate : uint8_t { OnEdit = 0, OnReturn };

enum class UIInputTextEvent : uint8_t { OnValueChanged = 0, OnSubmit, OnEndEdit, Count };

inline const char *UIInputTextEventName(UIInputTextEvent e) {
  switch (e) {
    case UIInputTextEvent::OnValueChanged: return "OnValueChanged";
    case UIInputTextEvent::OnSubmit:       return "OnSubmit";
    case UIInputTextEvent::OnEndEdit:      return "OnEndEdit";
    default:                               return "?";
  }
}

using UIInputTextEvents = std::array<UIEventList, (size_t)UIInputTextEvent::Count>;

// A single line of text the user types into: clicking it starts editing (a caret, Shift/drag to
// select, Ctrl+A / C / X / V), Return submits, Escape puts back what was there, clicking
// elsewhere ends it. It draws its own text over the entity's background (a Panel, say); the
// Placeholder shows while it's empty. A call on its events whose method takes a string can be
// given the text itself (its "Text" argument).
struct InputTextComponent {
  std::string Text;
  std::string Placeholder = "Enter text...";
  UIInputTextUpdate UpdateOn = UIInputTextUpdate::OnEdit;
  int32_t CharacterLimit = 0; // 0: no limit
  bool SelectAllOnFocus = false;
  bool Password = false; // shows a * for each character (and can't be copied from)

  AssetHandle Font = 0; // 0: the default font
  float FontSize = 24.0f;
  TextAlignment Alignment = TextAlignment::Left; // (while it fits; a longer text scrolls)
  glm::vec4 TextColor{0.1f, 0.1f, 0.1f, 1.0f};
  glm::vec4 PlaceholderColor{0.5f, 0.5f, 0.5f, 0.75f};
  glm::vec4 CaretColor{0.1f, 0.1f, 0.1f, 1.0f};
  glm::vec4 SelectionColor{0.65f, 0.78f, 1.0f, 0.75f};
  glm::vec2 Padding{10.0f, 6.0f}; // canvas units, inside the rect

  UIInputTextEvents Events;

  // Runtime only (not saved): where the caret and the selection's other end are (byte offsets
  // into Text, on character boundaries), and how far the text is scrolled left.
  int32_t Caret = 0, Anchor = 0;
  float Scroll = 0.0f;

  bool EditDirty = false;
  bool PrefabDirty = false;
};

} // namespace CatEngine
