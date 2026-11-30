#pragma once

#include "Camera.h"
#include "CatEngine/Core/TimeStep.h"
#include "CatEngine/Event/Event.h"
#include "CatEngine/Event/MouseEvent.h"

#include <glm/glm.hpp>

namespace CatEngine {

// Everything that places the editor camera; saved per scene (see ProjectConfig::SceneCameras).
struct EditorCameraState {
  glm::vec3 FocalPoint{0.0f};
  float Distance = 10.0f;
  float Pitch = 0.0f, Yaw = 0.0f;
  bool View3D = false; // the editor's 2D/3D mode (grid on XY or XZ) for this scene
};

class EditorCamera : public Camera {
public:
  EditorCamera() = default;
  EditorCamera(float fov, float aspectRatio, float nearClip, float farClip);

  void OnUpdate(Time time);
  void OnEvent(Event &e);

  inline float GetDistance() const { return m_Distance; }
  inline void SetDistance(float distance) { m_Distance = distance; }

  inline void SetViewportSize(float width, float height) {
    m_ViewportWidth = width;
    m_ViewportHeight = height;
    UpdateProjection();
  }

  const glm::mat4 &GetViewMatrix() const { return m_ViewMatrix; }
  glm::mat4 GetViewProjection() const { return m_Projection * m_ViewMatrix; }

  glm::vec3 GetUpDirection() const;
  glm::vec3 GetRightDirection() const;
  glm::vec3 GetForwardDirection() const;
  const glm::vec3 &GetPosition() const { return m_Position; }
  glm::quat GetOrientation() const;

  float GetPitch() const { return m_Pitch; }
  float GetFOV() const { return m_FOV; } // degrees, vertical
  float GetYaw() const { return m_Yaw; }

  void AllowEvents(bool allow) { m_AllowEvents = allow; }

  EditorCameraState GetState() const { return {m_FocalPoint, m_Distance, m_Pitch, m_Yaw}; }
  void SetState(const EditorCameraState &state);
  const glm::vec3 &GetFocalPoint() const { return m_FocalPoint; }

  // Looks at `center` from just far enough that a sphere of `radius` fits the view (both the
  // vertical and horizontal field of view). `resetRotation` also faces straight down -Z.
  void Frame(const glm::vec3 &center, float radius, bool resetRotation = false);

  // Drags the view by a screen-pixel delta so the point under the cursor stays under it (at the
  // focal distance), whatever the zoom.
  void PanPixels(const glm::vec2 &pixelDelta);
  // Moves the camera (and what it looks at) by a world-space offset.
  void Move(const glm::vec3 &offset);
  // Fly-through look: turns the camera where it stands (not around its focal point).
  void FlyLook(const glm::vec2 &pixelDelta);
  // Orbit: turns around the focal point, which stays put.
  void Orbit(const glm::vec2 &pixelDelta);

  // 2D: the camera faces down -Z and can't turn (Alt+left-drag pans instead of rotating).
  void SetRotationLocked(bool locked);
  bool IsRotationLocked() const { return m_RotationLocked; }

private:
  void UpdateProjection();
  void UpdateView();

  bool OnMouseScrolled(MouseScrolledEvent &e);

  void MousePan(const glm::vec2 &delta);
  void MouseRotate(const glm::vec2 &delta);
  void MouseZoom(float delta);

  glm::vec3 CalculatePosition() const;

  std::pair<float, float> PanSpeed() const;
  float RotationSpeed() const;
  float ZoomSpeed() const;

private:
  bool m_AllowEvents;
  bool m_RotationLocked = false;

  float m_FOV = 45.f, m_AspectRatio = 1.778f, m_NearClip = 0.1f,
        m_FarClip = 1000.f;

  glm::mat4 m_ViewMatrix;
  glm::vec3 m_Position = {0.f, 0.f, 0.f};
  glm::vec3 m_FocalPoint = {0.f, 0.f, 0.f};

  glm::vec2 m_InitialMousePosition;

  float m_Distance = 10.f;
  float m_Pitch = 0.f, m_Yaw = 0.f;

  float m_ViewportWidth = 1280, m_ViewportHeight = 720;

  friend class EditorLayer;
};

} // namespace CatEngine
