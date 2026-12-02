#pragma once

#include "CatEngine/Core/UUID.h"

#include <glm/glm.hpp>

namespace CatEngine {

enum class UIAnchorPreset : uint8_t {
  TopLeft = 0,
  TopCenter,
  TopRight,
  MiddleLeft,
  Center,
  MiddleRight,
  BottomLeft,
  BottomCenter,
  BottomRight,
  StretchAll,
  Custom
};

struct UIScreenRect {
  glm::vec2 Min{0.0f, 0.0f};
  glm::vec2 Max{0.0f, 0.0f};

  glm::vec2 GetSize() const { return Max - Min; }
  glm::vec2 GetCenter() const { return (Min + Max) * 0.5f; }
  bool IsValid() const { return Max.x > Min.x && Max.y > Min.y; }

  bool Contains(const glm::vec2 &p) const {
    return p.x >= Min.x && p.x <= Max.x && p.y >= Min.y && p.y <= Max.y;
  }
};

enum class UIEventType : uint8_t {
  PointerEnter, PointerExit,
  PointerDown, PointerUp, PointerClick,
  BeginDrag, Drag, EndDrag,
  Scroll,
  Select, Deselect, Submit, Cancel, Move,
  // Sent by the built-in controls when the user changes them. Added last so the bits above
  // keep their values. They bubble from the control up to the first script that handles them.
  ValueChanged,   // Slider: UIEvent::Value
  OptionSelected  // Dropdown: UIEvent::Index
};

enum class UISliderDirection : uint8_t { LeftToRight = 0, RightToLeft, BottomToTop, TopToBottom };

enum class UINavDirection : uint8_t { None, Left, Right, Up, Down };
enum class UITransition   : uint8_t { None, ColorTint };

struct UIEvent {
  UIEventType Type{};
  UUID Target = 0;
  glm::vec2 Position{0.0f}; // viewport pixels, Y-up
  glm::vec2 Delta{0.0f};    // Drag: movement this frame. Scroll: wheel delta.
  uint8_t Button = 0;       // 0 left, 1 right, 2 middle
  int ClickCount = 0;       // PointerClick only (2 = double click)
  UINavDirection Direction = UINavDirection::None; // Move only
  float Value = 0.0f;       // ValueChanged only
  int32_t Index = 0;        // OptionSelected only
  UUID Source = 0;          // ValueChanged / OptionSelected: the control that changed
};

// Fed by your viewport panel once per frame. One-shot fields are consumed on use.
struct UIInputFrame {
  bool PointerValid = false;       // pointer is over the game view
  glm::vec2 PointerPos{0.0f};      // viewport pixels, Y-up
  std::array<bool, 3> Buttons{};   // held state: left, right, middle
  glm::vec2 Scroll{0.0f};          // one-shot
  UINavDirection Move = UINavDirection::None; // one-shot (use key-repeat)
  bool Submit = false, Cancel = false;        // one-shot
  bool TabNext = false, TabPrev = false;      // one-shot
};

// Inherited down the hierarchy during layout.
struct UIGroupState {
  float Alpha = 1.0f;
  bool Interactable = true;
  bool BlocksRaycasts = true;
};

struct UIDrawItem {
  UUID Entity = 0;
  float Scale = 1.0f;          // canvas scale (will matter for text later)
  float Alpha = 1.0f;          // accumulated CanvasGroup alpha
  bool Interactable = true;    // accumulated CanvasGroup state
  bool BlocksRaycasts = true;
  UUID TintSource = 0;         // selectable whose tint applies to this node's graphics
  UUID Canvas = 0;             // the canvas this node is laid out in (see Scene::UICanvasSpace)
  bool Clipped = false;        // inside a masking Grid Layout: only the part within Clip shows / is hit
  UIScreenRect Clip{};
  uint32_t SubtreeCount = 0;   // items after this one that are its descendants
};

// What a UI draw pass covers: the editor's view of every canvas, the game's screen-space
// canvases (flat over the camera output), or its world-space canvases (with the world).
enum class UIDrawPass : uint8_t { Editor, GameScreen, GameWorld };

// Where one canvas lives: the size it is laid out at, its scale, and how its canvas units map
// into the world. Rebuilt every layout pass.
struct UICanvasSpace {
  UUID Canvas = 0;
  glm::vec2 LayoutSize{1920.0f, 1080.0f};
  float Scale = 1.0f;
  glm::mat4 CanvasToWorld{1.0f};
  bool World = false;          // World Space canvas
  bool VisibleInGame = true;   // drawn in the game view (its camera is the one rendering)
  UUID Camera = 0;             // Camera mode: the camera entity it's attached to
};

struct UIHandlerDesc { UIEventType Type; const char *Method; };

inline constexpr UIHandlerDesc kUIHandlers[] = {
  {UIEventType::PointerEnter, "OnPointerEnter"}, {UIEventType::PointerExit, "OnPointerExit"},
  {UIEventType::PointerDown,  "OnPointerDown"},  {UIEventType::PointerUp,   "OnPointerUp"},
  {UIEventType::PointerClick, "OnPointerClick"}, {UIEventType::BeginDrag,   "OnBeginDrag"},
  {UIEventType::Drag,         "OnDrag"},         {UIEventType::EndDrag,     "OnEndDrag"},
  {UIEventType::Scroll,       "OnScroll"},       {UIEventType::Select,      "OnSelect"},
  {UIEventType::Deselect,     "OnDeselect"},     {UIEventType::Submit,      "OnSubmit"},
  {UIEventType::Cancel,       "OnCancel"},       {UIEventType::Move,        "OnMove"},
  {UIEventType::ValueChanged, "OnValueChanged"}, {UIEventType::OptionSelected, "OnOptionSelected"},
};

}
