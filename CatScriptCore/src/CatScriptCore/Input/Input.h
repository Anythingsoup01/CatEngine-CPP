#pragma once

#include "KeyCodes.h"

#include "CatScriptCore/Types/Vector.h"

#include "CatScriptCore/InternalCalls/InternalCalls.h"

#include <cstdint>
#include <string>

namespace CatEngine {

enum class MouseButton : int32_t { Left = 0, Right = 1, Middle = 2 };

// What the cursor looks like over the game (Input::SetCursorShape).
enum class CursorShape : int32_t { Arrow = 0, Hand = 1, Text = 2 };

class Input {
public:
  // This is a continuos check to see if the user is pressing a key
  static bool KeyPressed(KeyCode key);

  // This is a One time check for when the key is up
  static bool KeyReleased(KeyCode key);

  // Held down (every frame while it is).
  static bool MouseButtonPressed(MouseButton button);
  static bool MouseButtonReleased(MouseButton button);

  // The cursor in window pixels, from the top-left corner.
  static Vector2 GetMousePosition();
  // How far the mouse moved since the last frame, in pixels (while the cursor is locked too:
  // that's how a locked cursor is read, e.g. to turn a first-person camera).
  static Vector2 GetMouseDelta();
  // How far the wheel turned since the last frame, in notches: +Y away from the user (up), +X
  // right (a tilting wheel, a touchpad).
  static Vector2 GetMouseWheel() {
    Vector2 wheel(0.0f, 0.0f);
    if (Input_GetMouseWheel)
      Input_GetMouseWheel(&wheel);
    return wheel;
  }
  // The cursor's shape over the game: call every frame it should show (a link under the pointer:
  // Hand; text that can be selected or typed in: Text). Not asked for, it's the arrow.
  static void SetCursorShape(CursorShape shape) {
    if (Input_SetCursorShape)
      Input_SetCursorShape((int32_t)shape);
  }

  // ---- Typing (a text field of the game's own, a web page) ----
  // What was typed during the last frame, UTF-8, as the keyboard layout made it ("" for none).
  // Not while one of the editor's own fields has the keyboard.
  static std::string GetTypedText() {
    const char *text = Input_GetTypedText ? Input_GetTypedText() : nullptr;
    return text ? text : "";
  }
  // Pressed during the last frame, or repeated while held (for Backspace, the arrows, Enter).
  static bool WasKeyTyped(KeyCode key) { return Input_WasKeyTyped && Input_WasKeyTyped(key); }
  // Call every frame while something of yours has text focus: in the editor, its shortcuts
  // (Delete, Ctrl+Z, Ctrl+C/V, W/E/R...) then leave the keys to the game.
  static void CaptureKeyboard() {
    if (Input_CaptureKeyboard)
      Input_CaptureKeyboard();
  }

  // ---- Cursor lock ----
  // Holds the cursor at the centre of the game view, hidden unless `hideCursor` is false. In
  // the editor it holds only while the game view is the selected panel: Escape lets go of it
  // until the game view is clicked again, and stopping play unlocks it.
  static void LockCursor(bool hideCursor = true);
  // Lets the cursor go, and shows it.
  static void UnlockCursor();
  // Locked right now (asked for and in effect): mouse movement is the player's to use.
  static bool IsCursorLocked();
  // Shown or hidden (locked or not: hidden and unlocked, it's hidden over the window).
  static void SetCursorVisible(bool visible);
  static bool IsCursorVisible();
};

} // namespace CatEngine
