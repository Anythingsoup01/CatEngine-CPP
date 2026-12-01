#include "ExampleScript.h"

void ExampleScript::OnStart() {
  const Vector3 position = GetComponent<Transform>().position();
  m_StartPosition = Vector2(position.X, position.Y);
  Console::Log("{} started at {}", DisplayName, m_StartPosition);
}

void ExampleScript::OnUpdate(float ts) {
  m_Time += ts;

  auto transform = GetComponent<Transform>();
  Vector3 position = transform.position();
  position.X += MoveSpeed * m_Direction * ts;
  transform.position() = position;

  // Back and forth every two seconds.
  if (Bounce && m_Time >= 2.0f) {
    m_Time = 0.0f;
    m_Direction = -m_Direction;
  }
}
