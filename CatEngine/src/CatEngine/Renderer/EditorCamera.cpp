#include "cepch.h" // IWYU pragma: keep

#include "EditorCamera.h"

#include "CatEngine/Core/Input.h"
#include "CatEngine/Core/KeyCodes.h"
#include "CatEngine/Core/MouseCodes.h"

#include <GLFW/glfw3.h>

#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/quaternion.hpp>

namespace CatEngine {

EditorCamera::EditorCamera(float fov, float aspectRatio, float nearClip,
                           float farClip)
    : m_FOV(fov), m_AspectRatio(aspectRatio), m_NearClip(nearClip),
      m_FarClip(farClip),
      Camera(
          glm::perspective(glm::radians(fov), aspectRatio, nearClip, farClip)) {
  CE_PROFILE_FUNCTION();
  UpdateView();
}

void EditorCamera::OnUpdate(Time time) {
  CE_PROFILE_FUNCTION();

  if (Input::IsKeyPressed(KeyCode::LeftAlt) && m_AllowEvents) {
    const glm::vec2 &mouse{Input::GetMouseX(), Input::GetMouseY()};
    glm::vec2 delta = (mouse - m_InitialMousePosition) * 0.003f;
    m_InitialMousePosition = mouse;

    if (Input::IsMouseButtonPressed(MouseCode::ButtonMiddle)) {
      MousePan(delta);
    } else if (Input::IsMouseButtonPressed(MouseCode::ButtonLeft)) {
      if (m_RotationLocked)
        MousePan(delta); // a 2D camera can't turn
      else
        MouseRotate(delta);
    } else if (Input::IsMouseButtonPressed(MouseCode::ButtonRight)) {
      MouseZoom(delta.y);
    }
    UpdateView();
  }
}

void EditorCamera::OnEvent(Event &e) {
  CE_PROFILE_FUNCTION();
  EventDispatcher dispatcher(e);
  if (m_AllowEvents)
    dispatcher.Dispatch<MouseScrolledEvent>(
        BIND_EVENT_FN(EditorCamera::OnMouseScrolled));
}

glm::vec3 EditorCamera::GetUpDirection() const {
  CE_PROFILE_FUNCTION();
  return glm::rotate(GetOrientation(), glm::vec3(0.f, 1.f, 0.f));
}

glm::vec3 EditorCamera::GetRightDirection() const {
  CE_PROFILE_FUNCTION();
  return glm::rotate(GetOrientation(), glm::vec3(1.f, 0.f, 0.f));
}

glm::vec3 EditorCamera::GetForwardDirection() const {
  CE_PROFILE_FUNCTION();
  return glm::rotate(GetOrientation(), glm::vec3(0.f, 0.f, -1.f));
}

glm::quat EditorCamera::GetOrientation() const {
  CE_PROFILE_FUNCTION();
  return glm::quat(glm::vec3(-m_Pitch, -m_Yaw, 0.f));
}

void EditorCamera::UpdateProjection() {
  CE_PROFILE_FUNCTION();
  m_AspectRatio = m_ViewportWidth / m_ViewportHeight;
  m_Projection = glm::perspective(glm::radians(m_FOV), m_AspectRatio,
                                  m_NearClip, m_FarClip);
}

void EditorCamera::SetState(const EditorCameraState &state) {
  CE_PROFILE_FUNCTION();
  m_FocalPoint = state.FocalPoint;
  m_Distance = std::max(state.Distance, 0.01f);
  m_Pitch = state.Pitch;
  m_Yaw = state.Yaw;
  UpdateView();
}

void EditorCamera::Frame(const glm::vec3 &center, float radius, bool resetRotation) {
  CE_PROFILE_FUNCTION();
  if (resetRotation)
    m_Pitch = m_Yaw = 0.0f;
  const float vHalf = glm::radians(m_FOV) * 0.5f;
  const float aspect = m_ViewportHeight > 0.0f ? m_ViewportWidth / m_ViewportHeight : m_AspectRatio;
  const float hHalf = std::atan(std::tan(vHalf) * aspect);
  const float half = std::min(vHalf, hHalf); // the tighter of the two decides
  m_FocalPoint = center;
  m_Distance = std::max(radius, 0.5f) / std::sin(half) * 1.08f; // a little margin
  UpdateView();
}

void EditorCamera::PanPixels(const glm::vec2 &pixelDelta) {
  CE_PROFILE_FUNCTION();
  // World units per screen pixel at the focal distance.
  const float upp = 2.0f * m_Distance * std::tan(glm::radians(m_FOV) * 0.5f) / std::max(m_ViewportHeight, 1.0f);
  m_FocalPoint += -GetRightDirection() * pixelDelta.x * upp;
  m_FocalPoint += GetUpDirection() * pixelDelta.y * upp;
  UpdateView();
}

void EditorCamera::SetRotationLocked(bool locked) {
  CE_PROFILE_FUNCTION();
  m_RotationLocked = locked;
  if (locked) {
    m_Pitch = m_Yaw = 0.0f;
    UpdateView();
  }
}

void EditorCamera::FlyLook(const glm::vec2 &pixelDelta) {
  CE_PROFILE_FUNCTION();
  if (m_RotationLocked)
    return;
  const glm::vec3 position = m_Position; // stays put; the focal point swings around it
  constexpr float kRadiansPerPixel = 0.0035f;
  m_Yaw += pixelDelta.x * kRadiansPerPixel;
  m_Pitch = std::clamp(m_Pitch + pixelDelta.y * kRadiansPerPixel, -1.55f, 1.55f);
  m_FocalPoint = position + GetForwardDirection() * m_Distance;
  UpdateView();
}

void EditorCamera::Orbit(const glm::vec2 &pixelDelta) {
  CE_PROFILE_FUNCTION();
  if (m_RotationLocked)
    return;
  constexpr float kRadiansPerPixel = 0.005f;
  m_Yaw += pixelDelta.x * kRadiansPerPixel;
  m_Pitch = std::clamp(m_Pitch + pixelDelta.y * kRadiansPerPixel, -1.55f, 1.55f);
  UpdateView();
}

void EditorCamera::Move(const glm::vec3 &offset) {
  CE_PROFILE_FUNCTION();
  m_FocalPoint += offset;
  UpdateView();
}

void EditorCamera::UpdateView() {
  CE_PROFILE_FUNCTION();
  m_Position = CalculatePosition();
  glm::quat orientation = GetOrientation();
  m_ViewMatrix =
      glm::translate(glm::mat4(1.f), m_Position) * glm::toMat4(orientation);
  m_ViewMatrix = glm::inverse(m_ViewMatrix);
}

bool EditorCamera::OnMouseScrolled(MouseScrolledEvent &e) {
  CE_PROFILE_FUNCTION();
  float delta = e.GetYOffset() * 0.1f;
  MouseZoom(delta);
  UpdateView();
  return false;
}

void EditorCamera::MousePan(const glm::vec2 &delta) {
  CE_PROFILE_FUNCTION();
  auto [xSpeed, ySpeed] = PanSpeed();
  m_FocalPoint += -GetRightDirection() * delta.x * xSpeed * m_Distance;
  m_FocalPoint += GetUpDirection() * delta.y * ySpeed * m_Distance;
}

void EditorCamera::MouseRotate(const glm::vec2 &delta) {
  CE_PROFILE_FUNCTION();
  float yawSign = GetUpDirection().y < 0 ? -1.f : 1.f;
  m_Yaw += yawSign * delta.x * RotationSpeed();
  m_Pitch += delta.y * RotationSpeed();
}

void EditorCamera::MouseZoom(float delta) {
  CE_PROFILE_FUNCTION();
  m_Distance -= delta * ZoomSpeed();
  if (m_Distance < 1.f) {
    m_FocalPoint += GetForwardDirection();
    m_Distance = 1.f;
  }
}

glm::vec3 EditorCamera::CalculatePosition() const {
  CE_PROFILE_FUNCTION();
  return m_FocalPoint - GetForwardDirection() * m_Distance;
}

std::pair<float, float> EditorCamera::PanSpeed() const {
  CE_PROFILE_FUNCTION();
  float x = std::min(m_ViewportWidth / 1000.f, 2.4f); // max = 2.4f
  float xFactor = 0.0366f * (x * x) - 0.1778f * x + 0.3021f;

  float y = std::min(m_ViewportHeight / 1000.f, 2.4f); // max = 2.4f
  float yFactor = 0.0366f * (y * y) - 0.1778f * x + 0.3021f;

  return {xFactor, yFactor};
}

float EditorCamera::RotationSpeed() const { CE_PROFILE_FUNCTION(); return 0.8f; }

float EditorCamera::ZoomSpeed() const {
  CE_PROFILE_FUNCTION();
  float distance = m_Distance * 0.2f;
  distance = std::max(distance, 0.f);
  float speed = distance * distance;
  speed = std::min(speed, 100.f);
  return speed;
}
} // namespace CatEngine
