#include "cepch.h" // IWYU pragma: keep

#include "Input.h"

#include "Application.h"

#include <GLFW/glfw3.h>

namespace CatEngine {
bool Input::IsKeyPressed(KeyCode keycode) {
  CE_PROFILE_FUNCTION();
  auto window = Application::Get().GetWindow().Get();
  auto state = glfwGetKey(window, static_cast<int32_t>(keycode));
  return state == GLFW_PRESS;
}

bool Input::IsKeyReleased(KeyCode keycode) {
  CE_PROFILE_FUNCTION();
  auto window = Application::Get().GetWindow().Get();
  auto state = glfwGetKey(window, static_cast<int32_t>(keycode));
  return state == GLFW_RELEASE;
}

KeyMod Input::GetHeldModifiers() {
  CE_PROFILE_FUNCTION();
  KeyMod held = KeyMod::None;
  if (IsKeyPressed(KeyCode::LeftControl) || IsKeyPressed(KeyCode::RightControl)) held = held | KeyMod::Ctrl;
  if (IsKeyPressed(KeyCode::LeftShift)   || IsKeyPressed(KeyCode::RightShift))   held = held | KeyMod::Shift;
  if (IsKeyPressed(KeyCode::LeftAlt)     || IsKeyPressed(KeyCode::RightAlt))     held = held | KeyMod::Alt;
  if (IsKeyPressed(KeyCode::LeftSuper)   || IsKeyPressed(KeyCode::RightSuper))   held = held | KeyMod::Super;
  return held;
}

bool Input::IsModifierDown(KeyMod mods) {
  CE_PROFILE_FUNCTION();
  const KeyMod held = GetHeldModifiers();
  for (KeyMod m : {KeyMod::Ctrl, KeyMod::Shift, KeyMod::Alt, KeyMod::Super})
    if ((mods & m) && !(held & m))
      return false;
  return true;
}

bool Input::IsKeyPressed(const KeyCombo &combo) {
  CE_PROFILE_FUNCTION();
  if (!IsKeyPressed(combo.Key))
    return false;

  const KeyMod held = GetHeldModifiers();
  for (KeyMod m : {KeyMod::Ctrl, KeyMod::Shift, KeyMod::Alt, KeyMod::Super}) {
    const bool wanted = combo.Mods & m;
    const bool down = held & m;
    if (wanted && !down) return false;
    if (combo.Exact && !wanted && down) return false;
  }
  return true;
}

bool Input::IsKeyReleased(const KeyCombo &combo) {
  CE_PROFILE_FUNCTION();
  return !IsKeyPressed(combo);
}

// Edge-triggered: true on the first call where the combo is down after it was up.
// Call it at most once per frame for a given combo.
bool Input::IsComboTriggered(const KeyCombo &combo) {
  CE_PROFILE_FUNCTION();
  const uint32_t id = (uint32_t)combo.Key | ((uint32_t)combo.Mods << 16) | ((combo.Exact ? 1u : 0u) << 24);
  const bool now = IsKeyPressed(combo);
  bool &was = s_ComboState[id];
  const bool triggered = now && !was;
  was = now;
  return triggered;
}

bool Input::IsChordPressed(std::initializer_list<KeyCode> keys) {
  CE_PROFILE_FUNCTION();
  for (KeyCode k : keys)
    if (!IsKeyPressed(k))
      return false;
  return keys.size() > 0;
}

bool Input::IsMouseButtonPressed(MouseCode button) {
  CE_PROFILE_FUNCTION();
  auto window = Application::Get().GetWindow().Get();
  auto state = glfwGetMouseButton(window, static_cast<int32_t>(button));
  return state == GLFW_PRESS;
}

bool Input::IsMouseButtonReleased(MouseCode button) {
  CE_PROFILE_FUNCTION();
  auto window = Application::Get().GetWindow().Get();
  auto state = glfwGetMouseButton(window, static_cast<int32_t>(button));
  return state == GLFW_RELEASE;
}

std::pair<float, float> Input::GetCursorLockCenter() {
  if (s_HasLockCenter)
    return {s_LockCenterX, s_LockCenterY};
  const Window &window = Application::Get().GetWindow();
  return {window.GetWidth() * 0.5f, window.GetHeight() * 0.5f};
}

void Input::AddTyped(uint32_t c) {
  std::string &s = s_PendingTyped;
  if (c < 0x80) {
    s += (char)c;
  } else if (c < 0x800) {
    s += (char)(0xC0 | (c >> 6));
    s += (char)(0x80 | (c & 0x3F));
  } else if (c < 0x10000) {
    s += (char)(0xE0 | (c >> 12));
    s += (char)(0x80 | ((c >> 6) & 0x3F));
    s += (char)(0x80 | (c & 0x3F));
  } else if (c < 0x110000) {
    s += (char)(0xF0 | (c >> 18));
    s += (char)(0x80 | ((c >> 12) & 0x3F));
    s += (char)(0x80 | ((c >> 6) & 0x3F));
    s += (char)(0x80 | (c & 0x3F));
  }
}

void Input::UpdateCursor() {
  CE_PROFILE_FUNCTION();
  GLFWwindow *window = Application::Get().GetWindow().Get();
  if (!window)
    return;
  // Locked: GLFW's disabled cursor (hidden, held, moving without bounds; a visible one is drawn
  // at the centre: see ImGuiLayer). Unlocked but hidden: hidden over the window.
  // (A script's hiding, like its lock, holds only while the game is selected: see SuspendCursorLock.)
  const int mode = IsCursorLockActive() ? GLFW_CURSOR_DISABLED
                   : (s_CursorVisible || s_LockSuspended) ? GLFW_CURSOR_NORMAL
                                                          : GLFW_CURSOR_HIDDEN;
  bool changed = false;
  // Against the window's actual mode, not the one set last: something else (ImGui's backend
  // sets the cursor every frame it's allowed to) may have changed it since.
  if (mode != glfwGetInputMode(window, GLFW_CURSOR) || mode != s_AppliedMode) {
    const bool wasLocked = s_AppliedMode == GLFW_CURSOR_DISABLED;
    const auto [cx, cy] = GetCursorLockCenter();
    glfwSetInputMode(window, GLFW_CURSOR, mode);
    if (glfwRawMouseMotionSupported())
      glfwSetInputMode(window, GLFW_RAW_MOUSE_MOTION, mode == GLFW_CURSOR_DISABLED ? GLFW_TRUE : GLFW_FALSE);
    // Held at the centre, and let go there, where the platform lets a program move the cursor.
    // Wayland doesn't (GLFW reports an error for trying): there the compositor holds the
    // pointer where it was while it's locked, and lets it go there.
    if ((mode == GLFW_CURSOR_DISABLED || wasLocked) && glfwGetPlatform() != GLFW_PLATFORM_WAYLAND)
      glfwSetCursorPos(window, cx, cy);
    s_AppliedMode = mode;
    changed = true;
  }
  double x = 0, y = 0;
  glfwGetCursorPos(window, &x, &y);
  if (s_HasLastPosition && !changed) {
    s_DeltaX = (float)(x - s_LastX);
    s_DeltaY = (float)(y - s_LastY);
  } else {
    s_DeltaX = s_DeltaY = 0.0f;
  }
  s_LastX = x;
  s_LastY = y;
  s_HasLastPosition = true;
}

std::pair<float, float> Input::GetMousePosition() {
  CE_PROFILE_FUNCTION();
  if (IsCursorLockActive())
    return GetCursorLockCenter(); // (it's held there)
  auto window = Application::Get().GetWindow().Get();
  double xpos, ypos;
  glfwGetCursorPos(window, &xpos, &ypos);

  return {(float)xpos, (float)ypos};
}

float Input::GetMouseX() {
  CE_PROFILE_FUNCTION();
  auto [x, y] = GetMousePosition();

  return x;
}

float Input::GetMouseY() {
  CE_PROFILE_FUNCTION();
  auto [x, y] = GetMousePosition();
  return y;
}
float Input::GetMouseXOffset() {
  CE_PROFILE_FUNCTION();
  float offset = 0;

  if (m_MouseOffsetX == 0) {
    m_MouseOffsetX = GetMouseX();
  } else if (m_MouseOffsetX != GetMouseX()) {
    offset = m_MouseOffsetX - GetMouseX();
    m_MouseOffsetX = 0;
  }

  return offset;
}
float Input::GetMouseYOffset() {
  CE_PROFILE_FUNCTION();
  float offset = 0;

  if (m_MouseOffsetY == 0) {
    m_MouseOffsetY = GetMouseY();
  } else if (m_MouseOffsetY != GetMouseY()) {
    offset = m_MouseOffsetY - GetMouseY();
    m_MouseOffsetY = 0;
  }
  return offset;
}
} // namespace CatEngine
