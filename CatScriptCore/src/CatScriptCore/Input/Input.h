#pragma once

#include "KeyCodes.h"

#include "CatScriptCore/Types/Vector.h"

#include <cstdint>

namespace CatEngine {

enum class MouseButton : int32_t { Left = 0, Right = 1, Middle = 2 };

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
