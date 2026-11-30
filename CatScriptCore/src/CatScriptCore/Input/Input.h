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
  // How far the cursor moved since the last frame, in pixels.
  static Vector2 GetMouseDelta();
};

} // namespace CatEngine
