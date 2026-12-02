#pragma once

#include "KeyCodes.h"
#include "MouseCodes.h"

#include <string>
#include <vector>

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

  // ---- Cursor lock ----
  // A locked cursor is held at the lock centre (the game view's centre; the window's by
  // default) and hidden unless made visible; the mouse still reports how it moves (GetMouseDelta).
  static void SetCursorLocked(bool locked) { s_CursorLocked = locked; }
  static bool IsCursorLocked() { return s_CursorLocked; } // (asked for: it may be suspended)
  static void SetCursorVisible(bool visible) { s_CursorVisible = visible; }
  static bool IsCursorVisible() { return s_CursorVisible; }
  // The editor holds a script's lock and hiding off while the user is out of the game (another
  // panel selected, Escape), and resumes them.
  static void SuspendCursorLock(bool suspended) { s_LockSuspended = suspended; }
  static bool IsCursorLockSuspended() { return s_LockSuspended; }
  static bool IsCursorLockActive() { return s_CursorLocked && !s_LockSuspended; }
  // The cursor is the engine's to show (not normal: locked, or hidden by a script).
  static bool IsCursorOverridden() { return IsCursorLockActive() || (!s_CursorVisible && !s_LockSuspended); }
  // Where a locked cursor is held, in window pixels (set every frame by whoever shows the game;
  // nothing set: the window's centre).
  static void SetCursorLockCenter(float x, float y) {
    s_LockCenterX = x;
    s_LockCenterY = y;
    s_HasLockCenter = true;
  }
  static std::pair<float, float> GetCursorLockCenter();
  // Unlocked and visible (play stopped).
  static void ResetCursor() {
    s_CursorLocked = false;
    s_CursorVisible = true;
    s_LockSuspended = false;
  }
  // Once a frame, before the layers update: applies the cursor's mode to the window and
  // measures how far the mouse moved.
  static void UpdateCursor();
  // How far the mouse moved during the last frame, in pixels (locked too).
  static std::pair<float, float> GetMouseDelta() { return {s_DeltaX, s_DeltaY}; }
  // How far the wheel turned during the last frame, in notches (+y: away from the user, up;
  // +x: right, on a tilting wheel or touchpad).
  static std::pair<float, float> GetMouseWheel() { return {s_WheelX, s_WheelY}; }
  static void AddWheel(float x, float y) { // (from the window's events)
    s_PendingWheelX += x;
    s_PendingWheelY += y;
  }

  // ---- Cursor shape ----
  // What the cursor looks like over the game, asked for every frame it should (a link under the
  // pointer: Hand); nothing asked for: the arrow. Shown from the next frame on.
  enum class CursorShape : int32_t { Arrow = 0, Hand = 1, Text = 2 };
  static void SetCursorShape(CursorShape shape) { s_PendingShape = shape; }
  static CursorShape GetCursorShape() { return s_Shape; }

  // ---- Typing (for text fields: a game's own, a web page) ----
  // What was typed during the last frame (UTF-8, as the keyboard layout made it), and the keys
  // pressed or repeated (held down) during it. Not while the editor's own text fields have the
  // keyboard.
  static const std::string &GetTypedText() { return s_Typed; }
  static bool WasKeyTyped(KeyCode key) {
    for (KeyCode k : s_TypedKeys)
      if (k == key)
        return true;
    return false;
  }
  // (from the window's events, then once a frame to publish them)
  static void AddTyped(uint32_t codepoint);
  static void AddTypedKey(KeyCode key) { s_PendingKeys.push_back(key); }
  // A script that has text focus (a web page, a text field of its own) holds the keyboard: the
  // editor's shortcuts (Delete, Ctrl+Z, W/E/R...) leave its keys alone. Asked for every frame.
  static void CaptureKeyboard() { s_PendingCapture = true; }

  // The system clipboard's text (UTF-8; empty when it holds none).
  static std::string GetClipboardText();
  static void SetClipboardText(const std::string &utf8);
  static bool IsKeyboardCaptured() { return s_Captured || s_PendingCapture; }
  static void PublishTyping() {
    s_Captured = s_PendingCapture;
    s_PendingCapture = false;
    s_Typed.swap(s_PendingTyped);
    s_PendingTyped.clear();
    s_TypedKeys.swap(s_PendingKeys);
    s_PendingKeys.clear();
  }

  // Once a frame, with PublishTyping: the wheel turned and the cursor shape asked for since the
  // last frame.
  static void PublishPointer() {
    s_WheelX = s_PendingWheelX;
    s_WheelY = s_PendingWheelY;
    s_PendingWheelX = s_PendingWheelY = 0.0f;
    s_Shape = s_PendingShape;
    s_PendingShape = CursorShape::Arrow;
  }

protected:
  Input() = default;

private:
  static inline std::unordered_map<uint32_t, bool> s_ComboState;
  static inline float s_WheelX = 0, s_WheelY = 0, s_PendingWheelX = 0, s_PendingWheelY = 0;
  static inline CursorShape s_Shape = CursorShape::Arrow, s_PendingShape = CursorShape::Arrow;
  static inline bool s_CursorLocked = false, s_CursorVisible = true, s_LockSuspended = false;
  static inline bool s_HasLockCenter = false;
  static inline float s_LockCenterX = 0, s_LockCenterY = 0;
  static inline int s_AppliedMode = 0; // the GLFW cursor mode set last (0: none yet)
  static inline bool s_HasLastPosition = false;
  static inline double s_LastX = 0, s_LastY = 0;
  static inline float s_DeltaX = 0, s_DeltaY = 0;
  static inline std::string s_Typed, s_PendingTyped;
  static inline bool s_Captured = false, s_PendingCapture = false;
  static inline std::vector<KeyCode> s_TypedKeys, s_PendingKeys;
};
} // namespace CatEngine
