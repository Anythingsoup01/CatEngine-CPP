#pragma once

#include "KeyCodes.h"
#include "MouseCodes.h"

namespace CatEngine {

enum class KeyMod : uint8_t {
  None  = 0,
  Ctrl  = 1 << 0, // either Control key
  Shift = 1 << 1, // either Shift key
  Alt   = 1 << 2, // either Alt key
  Super = 1 << 3, // either Super/Windows/Cmd key
};

constexpr KeyMod operator|(KeyMod a, KeyMod b) {
  return static_cast<KeyMod>(static_cast<uint8_t>(a) | static_cast<uint8_t>(b));
}
constexpr bool operator&(KeyMod a, KeyMod b) {
  return (static_cast<uint8_t>(a) & static_cast<uint8_t>(b)) != 0;
}

// A key plus modifiers, e.g. KeyCombo(KeyMod::Ctrl | KeyMod::Shift, KeyCode::S).
// exact = true: modifiers you did NOT list must be released (Ctrl+S won't fire on Ctrl+Shift+S).
struct KeyCombo {
public:
  constexpr KeyCombo() = default;
  constexpr KeyCombo(KeyCode key) : Key(key) {} // implicit: a plain key is a combo with no modifiers
  constexpr KeyCombo(KeyMod mods, KeyCode key, bool exact = true)
      : Mods(mods), Key(key), Exact(exact) {}

public:
  KeyMod Mods = KeyMod::None;
  KeyCode Key{};
  bool Exact = true;
};

class Input {
public:
  Input(const Input &) = delete;
  Input &operator=(const Input &) = delete;

  static bool IsKeyPressed(KeyCode keycode);
  static bool IsKeyReleased(KeyCode keycode);

  static bool IsModifierDown(KeyMod mods);                // all listed modifiers held
  static KeyMod GetHeldModifiers();
  static bool IsKeyPressed(const KeyCombo &combo);        // polling: true every frame while held
  static bool IsKeyReleased(const KeyCombo &combo);       // key up (or required modifiers not held)
  static bool IsComboTriggered(const KeyCombo &combo);    // true once per press (edge)
  static bool IsChordPressed(std::initializer_list<KeyCode> keys); // arbitrary keys, all held

  static bool IsMouseButtonPressed(MouseCode button);
  static bool IsMouseButtonReleased(MouseCode button);
  static std::pair<float, float> GetMousePosition();
  static float GetMouseX();
  static float GetMouseY();

  static float GetMouseXOffset();
  static float GetMouseYOffset();

  static void ResetMouseOffset() {
    m_MouseOffsetX = 0;
    m_MouseOffsetY = 0;
  }

protected:
  Input() = default;

private:
  static inline std::unordered_map<uint32_t, bool> s_ComboState;
  static inline float m_MouseOffsetX = 0, m_MouseOffsetY = 0;
};
} // namespace CatEngine
