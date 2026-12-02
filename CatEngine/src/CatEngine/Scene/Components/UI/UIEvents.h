#pragma once

#include "CatEngine/Core/UUID.h"

#include <glm/glm.hpp>


namespace CatEngine {

// Unity-style persistent events: a list of calls configured in the editor and saved with the
// scene, run when the event fires. A call targets one entity and either sets a property on it
// (a component field or object state) or calls a method on one of its scripts.

enum class UIArgType : uint8_t { None = 0, Bool, Int, Float, String, Vec2, Vec3, Color };

struct UIArgument {
  UIArgType Type = UIArgType::None;
  bool Bool = false;
  int32_t Int = 0;
  float Float = 0.0f;
  std::string String;
  glm::vec4 Vec{0.0f, 0.0f, 0.0f, 1.0f}; // Vec2 / Vec3 / Color use the leading components
};

enum class UICallKind : uint8_t {
  SetProperty = 0, // Member is a property id, e.g. "ObjectState.Active", "Text.Text"
  CallScript       // Member is "ClassName.Method"
};

struct UIPersistentCall {
  bool Enabled = true;
  UUID Target = 0;          // 0 = the entity that owns the event
  UICallKind Kind = UICallKind::SetProperty;
  std::string Member;       // empty = not configured yet
  UIArgument Argument;      // its Type follows the chosen property / method
  // Given the event's own value instead of Argument (an Input Text's text), when the event has
  // one of Argument's type.
  bool Dynamic = false;
};

struct UIEventList {
  std::vector<UIPersistentCall> Calls;
  bool Empty() const { return Calls.empty(); }
};

enum class UIButtonEvent : uint8_t { OnClick = 0, OnPressed, OnReleased, OnHoverEnter, OnHoverExit, Count };

inline const char *UIButtonEventName(UIButtonEvent e) {
  switch (e) {
    case UIButtonEvent::OnClick:      return "OnClick";
    case UIButtonEvent::OnPressed:    return "OnPressed";
    case UIButtonEvent::OnReleased:   return "OnReleased";
    case UIButtonEvent::OnHoverEnter: return "OnHoverEnter";
    case UIButtonEvent::OnHoverExit:  return "OnHoverExit";
    default:                          return "?";
  }
}

using UIButtonEvents = std::array<UIEventList, (size_t)UIButtonEvent::Count>;

} // namespace CatEngine
