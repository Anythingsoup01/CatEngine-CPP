#include "PlayerController.h"

#include <algorithm>
#include <cmath>

void PlayerController::OnStart() {
  if (!m_PlayerCamera) {
    // Only checking the root's own children
    m_PlayerCamera = FindChildWithComponent<Camera>(false);
  }
  if (m_PlayerCamera) {
    // Carry on from wherever the camera was set to look.
    const Vector3 rotation = m_PlayerCamera.transform().local_rotation();
    m_Pitch = rotation.X;
    m_Yaw = rotation.Y;
    Input::LockCursor(); // (hidden too)
  }
}

void PlayerController::OnUpdate(float ts) {
  if (!m_PlayerCamera)
    return;

  // Escape lets the mouse go; a click takes it back.
  if (Input::KeyPressed(KeyCode::Escape) && Input::IsCursorLocked())
    Input::UnlockCursor();
  else if (!Input::IsCursorLocked() && Input::MouseButtonPressed(MouseButton::Left))
    Input::LockCursor();

  // Look around only while the mouse is the game's (not while it's out in the editor).
  if (!Input::IsCursorLocked())
    return;
  const Vector2 delta = Input::GetMouseDelta();
  const float maxPitch = MaxLookAngle * 3.14159265f / 180.0f;
  m_Yaw -= delta.X * MouseSensitivity;   // right turns right
  m_Pitch -= delta.Y * MouseSensitivity; // up looks up
  m_Pitch = std::clamp(m_Pitch, -maxPitch, maxPitch);
  m_PlayerCamera.transform().local_rotation() = Vector3(m_Pitch, 0.0f, 0.0f);
  transform().local_rotation().y() = m_Yaw;
}

void PlayerController::OnFixedUpdate(float ts) {
  Rigidbody3D body = GetComponent<Rigidbody3D>();
  if (!body)
    return;

  // Where the camera faces, flat on the ground (looking up or down doesn't change the way you walk).
  const float forwardX = -std::sin(m_Yaw), forwardZ = -std::cos(m_Yaw);
  const float rightX = std::cos(m_Yaw), rightZ = -std::sin(m_Yaw);

  float ahead = 0.0f, across = 0.0f;
  if (Input::KeyPressed(KeyCode::W)) ahead += 1.0f;
  if (Input::KeyPressed(KeyCode::S)) ahead -= 1.0f;
  if (Input::KeyPressed(KeyCode::D)) across += 1.0f;
  if (Input::KeyPressed(KeyCode::A)) across -= 1.0f;

  float x = forwardX * ahead + rightX * across;
  float z = forwardZ * ahead + rightZ * across;
  const float length = std::sqrt(x * x + z * z);
  const float speed = MoveSpeed * (Input::KeyPressed(KeyCode::LeftShift) ? SprintMultiplier : 1.0f);
  if (length > 0.0f) {
    // (diagonals no faster than straight)
    x = x / length * speed;
    z = z / length * speed;
  }
  // Up and down stay physics' own (falling, for a Dynamic body).
  const Vector3 velocity = body.GetVelocity();
  body.SetVelocity(Vector3(x, velocity.Y, z));
}

void PlayerController::OnCollisionEnter(Object other) {}

void PlayerController::OnCollisionExit(Object other) {}
