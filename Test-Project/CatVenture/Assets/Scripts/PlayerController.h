#pragma once

#include <CatScriptCore/ScriptInclude.h>

#include <CatScriptCore/Asset/Prefab.h>

#include "PlayerHealth.h" // IWYU pragma: keep

using namespace CatEngine;

// First-person player: the mouse turns the camera (a child of the player), WASD walks the way
// the camera faces (Left Shift sprints). The body itself never turns: physics owns its rotation,
// and a capsule looks the same from every side.

Required(PlayerHealth);

class PlayerController : public Object {
public:
  Required(Rigidbody3D, CapsuleCollider3D);

  void OnStart();
  void OnUpdate(float ts);      // looking: every frame, so it's smooth
  void OnFixedUpdate(float ts); // walking: with the physics step

  void OnCollisionEnter(Object other);
  void OnCollisionExit(Object other);

public:
  float MoveSpeed = 5.0f;           // metres a second
  float SprintMultiplier = 1.8f;    // with Left Shift held
  float MouseSensitivity = 0.0025f; // radians per pixel of mouse movement
  float MaxLookAngle = 85.0f;       // degrees up or down

  Object m_PlayerCamera;

private:
  float m_Yaw = 0.0f;   // left / right, radians
  float m_Pitch = 0.0f; // up / down, radians
};
