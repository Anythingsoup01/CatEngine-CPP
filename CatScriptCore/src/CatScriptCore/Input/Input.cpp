#include "Input.h"

#include "CatScriptCore/InternalCalls/InternalCalls.h"

namespace CatEngine {

bool Input::KeyPressed(KeyCode key) { return Input_IsKeyPressed(key); }

bool Input::KeyReleased(KeyCode key) { return Input_IsKeyReleased(key); }

bool Input::MouseButtonPressed(MouseButton button) {
  return Input_IsMouseButtonPressed && Input_IsMouseButtonPressed((int32_t)button);
}

bool Input::MouseButtonReleased(MouseButton button) {
  return Input_IsMouseButtonReleased && Input_IsMouseButtonReleased((int32_t)button);
}

Vector2 Input::GetMousePosition() {
  Vector2 position(0.0f, 0.0f);
  if (Input_GetMousePosition)
    Input_GetMousePosition(&position);
  return position;
}

void Input::LockCursor(bool hideCursor) {
  if (Input_SetCursorVisible)
    Input_SetCursorVisible(!hideCursor);
  if (Input_SetCursorLocked)
    Input_SetCursorLocked(true);
}

void Input::UnlockCursor() {
  if (Input_SetCursorLocked)
    Input_SetCursorLocked(false);
  if (Input_SetCursorVisible)
    Input_SetCursorVisible(true);
}

bool Input::IsCursorLocked() { return Input_IsCursorLocked && Input_IsCursorLocked(); }

void Input::SetCursorVisible(bool visible) {
  if (Input_SetCursorVisible)
    Input_SetCursorVisible(visible);
}

bool Input::IsCursorVisible() { return !Input_IsCursorVisible || Input_IsCursorVisible(); }

Vector2 Input::GetMouseDelta() {
  Vector2 delta(0.0f, 0.0f);
  if (Input_GetMouseDelta)
    Input_GetMouseDelta(&delta);
  return delta;
}

} // namespace CatEngine
