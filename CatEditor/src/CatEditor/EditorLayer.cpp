#include "EditorLayer.h"

#include "CatEngine/AssetManager/AssetManager.h"

#include "CatEngine/Editor/IconManager.h"
#include "CatEngine/Editor/PanelManager.h"
#include "CatEngine/Editor/Panels/AssetBrowserPanel.h"
#include "CatEngine/Editor/Panels/ConsolePanel.h"
#include "CatEngine/Editor/Panels/InpectorPanel.h"
#include "CatEngine/Editor/Panels/SceneHierarchyPanel.h"
#include "CatEngine/Editor/Panels/AtlasEditorPanel.h"
#include "CatEngine/Prefab/PrefabManager.h"

#include <glm/gtc/type_ptr.hpp>

#include <imgui.h>
#include <imgui_internal.h>

#include <ImGuizmo.h>

namespace CatEngine {
void EditorLayer::OnAttach() {
  s_Instance = this;

  IconManager::Init();

  FramebufferSpecification fbSpec;
  fbSpec.Attachments = {FramebufferTextureFormat::RGBA8,
                        FramebufferTextureFormat::RED_INTEGER,
                        FramebufferTextureFormat::Depth};
  fbSpec.Width = 1280;
  fbSpec.Height = 720;
  m_SceneViewportPanel = SceneViewportPanel(fbSpec);
  m_SceneCameraPanel = SceneViewportPanel(fbSpec);

  m_EditorScene = CreateRef<Scene>();

  m_MouseInUse = false;

  m_SceneViewportPanel.SetContext(m_EditorScene);
  m_SceneCameraPanel.SetContext(m_EditorScene);
  ScriptEngine::GetMutable().SetSceneContext(m_EditorScene);
  m_CurrentScene = m_EditorScene;
  m_PanelManager = CreateScope<PanelManager>();

  m_PanelManager->AddPanel<SceneHierarchyPanel>("SceneHierarchyPanel", true);
  m_PanelManager->AddPanel<InspectorPanel>("InspectorPanel", true);
  m_PanelManager->AddPanel<AssetBrowserPanel>("AssetBrowserPanel", true);
  m_PanelManager->AddPanel<ConsolePanel>("ConsolePanel", true);
  m_PanelManager->AddPanel<AtlasEditorPanel>("AtlasEditorPanel", false);

  auto commandLineArgs = Application::Get().GetSpecification().CommandlineArgs;
  if (commandLineArgs.Count > 1) {
    auto projectFilePath = commandLineArgs[1];
    OpenProject(projectFilePath);
    m_ProjectActive = true;
  }

  m_EditorCamera = EditorCamera(30.f, 1.778f, 0.1f, 1000.f);
}

void EditorLayer::OnDetach() { s_Instance = nullptr; }

void EditorLayer::OnUpdate(Time deltaTime) {
  CE_PROFILE_FUNCTION();
  m_DeltaTime = deltaTime;

  // The mouse belongs to the viewport only while it's under the cursor (or held by a drag that
  // started there). Focus alone no longer counts, so moving onto another panel hands the mouse
  // over immediately. The keyboard follows focus or hover.
  m_BlockMouseEvents = !m_SceneViewportPanel.OwnsMouse();
  m_BlockKeyboardEvents = !(m_SceneViewportPanel.IsFocused() || m_SceneViewportPanel.IsHovered());

  if (m_ProjectActive) {
    Project::GetActive()->UpdateAssetManager();
    OnUpdateEditor(deltaTime);
    switch (m_SceneState) {
      case SceneState::Edit: {
        OnUpdateMainCameraPreview(deltaTime);
        ScriptEngine::GetMutable().PollJIT();
        break;
      }
      case SceneState::Play: {
        OnUpdateRuntime(deltaTime);
        break;
      }
      case SceneState::Simulate: {
        OnUpdateSimulation(deltaTime);
        break;
      }
      case SceneState::Pause: {
        OnUpdateRuntime(deltaTime);
        break;
      }
    }
  } else {
    OpenProject();
  }
}

void EditorLayer::OnImGuiDraw() {

  CE_PROFILE_FUNCTION();

  static bool dockspaceOpen = true;
  static ImGuiDockNodeFlags dockspace_flags = ImGuiDockNodeFlags_None;

  ImGuiWindowFlags window_flags =
      ImGuiWindowFlags_MenuBar | ImGuiWindowFlags_NoDocking;

  {
    const ImGuiViewport *viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    ImGui::SetNextWindowViewport(viewport->ID);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    window_flags |= ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                    ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove;
    window_flags |=
        ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus;
  }

  if (dockspace_flags & ImGuiDockNodeFlags_PassthruCentralNode)
    window_flags |= ImGuiWindowFlags_NoBackground;

  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
  ImGui::Begin("MyDockSpace", &dockspaceOpen, window_flags);
  ImGui::PopStyleVar(3);
  {
    // Submit the DockSpace
    ImGuiIO &io = ImGui::GetIO();
    if (io.ConfigFlags & ImGuiConfigFlags_DockingEnable) {
      ImGuiID dockspace_id = ImGui::GetID("MyDockSpace");
      ImGui::DockSpace(dockspace_id, ImVec2(0.0f, 0.0f), dockspace_flags);
    }
    io.FontGlobalScale = 1.25f;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});

    UI_MenuBar();
    UI_Viewport();

    m_PanelManager->OnImGuiRender();

    UI_Toolbar();

    ImGui::PopStyleVar();

    // After the PopStyleVar so the modal gets normal window padding.
    DrawUnsavedChangesPopup();
  }
  ImGui::End();
}

void EditorLayer::OnOverlayRender() {
  Renderer2D::BeginScene(m_EditorCamera);
  {
    Entity selectedEntity = m_PanelManager->GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel")->GetSelectedEntity();

    if (selectedEntity) {
      if (selectedEntity.HasComponent<RectTransformComponent>()) {
        OnUIOverlay(selectedEntity);
      } else {
        auto &tc = selectedEntity.GetComponent<TransformComponent>();
        glm::vec3 position = tc.WorldPosition;
        glm::mat4 rotation = glm::toMat4(glm::quat(tc.WorldRotation));
        glm::vec3 scale = tc.WorldScale;
        glm::mat4 transform = glm::translate(glm::mat4(1.f), position) * rotation * glm::scale(glm::mat4(1.f), scale);
        Renderer2D::DrawRect(transform, glm::vec4(0.85f, 0.1f, 0.85f, 1.0f));
      }
    }
  }

  {
    auto view = m_EditorScene->GetAllComponentsWith<TransformComponent, CircleCollider2DComponent>();

    for (auto entity : view) {
      auto [tc, cc2D] =
          view.get<TransformComponent, CircleCollider2DComponent>(entity);
      if (cc2D.ShowColliderBounds) {
        glm::vec3 position = tc.WorldPosition + glm::vec3(cc2D.Offset, 0.0001f);
        glm::vec3 scale = tc.WorldScale * glm::vec3(cc2D.Radius * 2.f);

        CircleRendererComponent crc;
        crc.Color = glm::vec4(0.2f, 0.2f, 0.95f, 1.0f);
        crc.Thickness = 0.025f;
        crc.Fade = 0.0001f;

        glm::mat4 transform = glm::translate(glm::mat4(1.f), position) *
                              glm::scale(glm::mat4(1.f), scale);
        Renderer2D::DrawCircle(transform, crc, -1);
      }
    }
  }

  {
    auto view = m_EditorScene->GetAllComponentsWith<TransformComponent,
                                                    BoxCollider2DComponent>();

    for (auto entity : view) {
      auto [tc, bc2D] =
          view.get<TransformComponent, BoxCollider2DComponent>(entity);
      if (bc2D.ShowColliderBounds) {
        glm::vec3 scale = tc.WorldScale * glm::vec3(bc2D.Size * 2.f, 1.f);

        // Thing to note - You have to translate & rotate Collider2D's after the
        // objecct itself
        glm::mat4 transform =
            glm::translate(glm::mat4(1.f), tc.WorldPosition) *
            glm::rotate(glm::mat4(1.0f), tc.WorldRotation.z,
                        glm::vec3(0, 0, 1)) *
            glm::translate(glm::mat4(1.0f), glm::vec3(bc2D.Offset, 0.001f)) *
            glm::rotate(glm::mat4(1.0f), glm::radians(bc2D.Rotation),
                        glm::vec3(0, 0, 1)) *
            glm::scale(glm::mat4(1.f), scale);

        Renderer2D::DrawRect(transform, glm::vec4(0.2f, 0.2f, 0.95f, 1.0f));
      }
    }
  }
  Renderer2D::EndScene();
}
void EditorLayer::OnUIOverlay(Entity selectedEntity) {
glm::mat4 toWorld;
  if (!m_CurrentScene->ComputeCanvasToWorld(toWorld))
    return; // no primary camera, so the UI isn't drawn either

  // Canvas pixels to world. A small z offset keeps lines in front of the UI quads.
  constexpr float z = 0.01f;
  auto W = [&](glm::vec2 p) { return glm::vec3(toWorld * glm::vec4(p, z, 1.0f)); };

  auto line = [&](glm::vec2 a, glm::vec2 b, const glm::vec4 &c) {
    Renderer2D::DrawLine(W(a), W(b), c, -1); // -1: don't pollute the picking buffer
  };
  auto box = [&](const UIScreenRect &r, const glm::vec4 &c) {
    line({r.Min.x, r.Min.y}, {r.Max.x, r.Min.y}, c);
    line({r.Max.x, r.Min.y}, {r.Max.x, r.Max.y}, c);
    line({r.Max.x, r.Max.y}, {r.Min.x, r.Max.y}, c);
    line({r.Min.x, r.Max.y}, {r.Min.x, r.Min.y}, c);
  };
  auto diamond = [&](glm::vec2 p, float s, const glm::vec4 &c) {
    line(p + glm::vec2(0, s), p + glm::vec2(s, 0), c);
    line(p + glm::vec2(s, 0), p + glm::vec2(0, -s), c);
    line(p + glm::vec2(0, -s), p + glm::vec2(-s, 0), c);
    line(p + glm::vec2(-s, 0), p + glm::vec2(0, s), c);
  };

  // 1. Canvas frame(s)
  for (auto id : m_CurrentScene->GetAllComponentsWith<CanvasComponent>()) {
    Entity canvas{id, m_CurrentScene.get()};
    if (const UIScreenRect *r = m_CurrentScene->GetUIRect(canvas.GetUUID()))
      box(*r, {0.55f, 0.55f, 0.6f, 1.0f});
  }

  if (!selectedEntity || !selectedEntity.HasComponent<RectTransformComponent>())
    return;

  const UIScreenRect *rect = m_CurrentScene->GetUIRect(selectedEntity.GetUUID());
  if (!rect)
    return;

  // 2. Selection outline
  box(*rect, {0.85f, 0.1f, 0.85f, 1.0f});

  const auto &rt = selectedEntity.GetComponent<RectTransformComponent>();
  const glm::vec2 size = rect->Max - rect->Min;

  // 3. Pivot (cross)
  const glm::vec2 pivot = rect->Min + size * rt.Pivot;
  const float arm = 8.0f;
  const glm::vec4 pivotColor{0.2f, 0.8f, 1.0f, 1.0f};
  line(pivot - glm::vec2(arm, 0), pivot + glm::vec2(arm, 0), pivotColor);
  line(pivot - glm::vec2(0, arm), pivot + glm::vec2(0, arm), pivotColor);

  // 4. Anchors, positioned inside the nearest ancestor that has a rect
  //    (pass-through nodes without a RectTransform have no rect of their own).
  const UIScreenRect *parentRect = FindParentUIRect(selectedEntity);

  // While dragging, show the parent's bounds and any edge we're snapped to.
  if (m_UIDrag.Active && m_UIDrag.Entity == selectedEntity.GetUUID() && m_UIDrag.HasParent) {
    const UIScreenRect &pr = m_UIDrag.ParentRect;
    box(pr, {0.35f, 0.75f, 1.0f, 0.5f});
    const glm::vec4 guide{0.2f, 1.0f, 0.6f, 1.0f};
    if (!std::isnan(m_UIDrag.SnapX))
      line({m_UIDrag.SnapX, pr.Min.y}, {m_UIDrag.SnapX, pr.Max.y}, guide);
    if (!std::isnan(m_UIDrag.SnapY))
      line({pr.Min.x, m_UIDrag.SnapY}, {pr.Max.x, m_UIDrag.SnapY}, guide);
  }

  if (parentRect) {
    const glm::vec2 ps = parentRect->Max - parentRect->Min;
    const glm::vec2 aMin = parentRect->Min + rt.AnchorMin * ps;
    const glm::vec2 aMax = parentRect->Min + rt.AnchorMax * ps;
    const glm::vec4 anchorColor{1.0f, 0.85f, 0.2f, 1.0f};

    if (rt.AnchorMin == rt.AnchorMax) {
      diamond(aMin, 7.0f, anchorColor);
    } else {
      diamond({aMin.x, aMin.y}, 7.0f, anchorColor);
      diamond({aMax.x, aMin.y}, 7.0f, anchorColor);
      diamond({aMax.x, aMax.y}, 7.0f, anchorColor);
      diamond({aMin.x, aMax.y}, 7.0f, anchorColor);
    }
  }

  // 5. Resize handles: corners and edge midpoints, a constant size on screen.
  if (CanEditUIRect(selectedEntity)) {
    const float half = 4.0f * CanvasUnitsPerScreenPixel();
    const glm::vec2 c = (rect->Min + rect->Max) * 0.5f;
    const glm::vec2 points[8] = {
        rect->Min, {rect->Max.x, rect->Min.y}, rect->Max, {rect->Min.x, rect->Max.y},
        {c.x, rect->Min.y}, {rect->Max.x, c.y}, {c.x, rect->Max.y}, {rect->Min.x, c.y}};
    const glm::vec4 fill{1.0f, 1.0f, 1.0f, 1.0f};
    const glm::vec4 edge{0.85f, 0.1f, 0.85f, 1.0f};
    for (const glm::vec2 &p : points) {
      const glm::mat4 t = toWorld * glm::translate(glm::mat4(1.0f), glm::vec3(p, z * 2.0f)) *
                          glm::scale(glm::mat4(1.0f), glm::vec3(half * 2.0f, half * 2.0f, 1.0f));
      Renderer2D::DrawQuad(t, fill, -1);
      box({p - glm::vec2(half), p + glm::vec2(half)}, edge);
    }
  }
}

bool EditorLayer::MouseToCanvas(glm::vec2 &out) {
  const ImVec2 m = ImGui::GetMousePos();
  return ScreenToCanvas({m.x, m.y}, out);
}

bool EditorLayer::ScreenToCanvas(const glm::vec2 &m, glm::vec2 &out) {
  glm::mat4 toWorld;
  if (!m_CurrentScene->ComputeCanvasToWorld(toWorld))
    return false;

  const glm::vec2 *b = m_SceneViewportPanel.GetPanelBounds();
  const glm::vec2 size = b[1] - b[0];
  if (size.x <= 0.0f || size.y <= 0.0f)
    return false;

  const glm::vec2 ndc{(m.x - b[0].x) / size.x * 2.0f - 1.0f,
                      1.0f - (m.y - b[0].y) / size.y * 2.0f};

  const glm::mat4 inv = glm::inverse(m_EditorCamera.GetViewProjection());
  glm::vec4 n = inv * glm::vec4(ndc, -1.0f, 1.0f); // OpenGL clip depth: -1..1
  glm::vec4 f = inv * glm::vec4(ndc,  1.0f, 1.0f);
  n /= n.w;
  f /= f.w;
  const glm::vec3 origin = n;
  const glm::vec3 dir = glm::vec3(f) - origin;

  const glm::vec3 planePoint = glm::vec3(toWorld * glm::vec4(0, 0, 0, 1));
  const glm::vec3 planeNormal = glm::normalize(glm::vec3(toWorld * glm::vec4(0, 0, 1, 0)));

  const float denom = glm::dot(planeNormal, dir);
  if (std::abs(denom) < 1e-6f)
    return false; // looking edge-on

  const float t = glm::dot(planeNormal, planePoint - origin) / denom;
  const glm::vec3 hit = origin + dir * t;

  const glm::vec4 local = glm::inverse(toWorld) * glm::vec4(hit, 1.0f);
  out = {local.x, local.y};
  return true;
}

float EditorLayer::CanvasUnitsPerScreenPixel() {
  const glm::vec2 *b = m_SceneViewportPanel.GetPanelBounds();
  const glm::vec2 c = (b[0] + b[1]) * 0.5f;
  glm::vec2 p0, p1;
  if (!ScreenToCanvas(c, p0) || !ScreenToCanvas(c + glm::vec2(1.0f, 0.0f), p1))
    return 1.0f;
  const float d = glm::length(p1 - p0);
  return d > 1e-6f ? d : 1.0f;
}

const UIScreenRect *EditorLayer::FindParentUIRect(Entity e) {
  UUID parentID = e.GetComponent<RelationshipComponent>().Parent;
  for (int guard = 0; parentID != 0 && guard < 64; ++guard) {
    if (const UIScreenRect *r = m_CurrentScene->GetUIRect(parentID))
      return r;
    Entity p = m_CurrentScene->GetEntityByUUID(parentID);
    if (!p)
      break;
    parentID = p.GetComponent<RelationshipComponent>().Parent;
  }
  return nullptr;
}

bool EditorLayer::CanEditUIRect(Entity e) {
  return m_SceneState == SceneState::Edit && e && e.HasComponent<RectTransformComponent>() &&
         !e.HasComponent<CanvasComponent>() &&          // canvases fill the screen, don't move them
         !e.GetComponent<ObjectStateComponent>().Locked &&
         m_CurrentScene->GetUIRect(e.GetUUID()) != nullptr; // only laid-out elements (under a canvas)
}

int EditorLayer::HitTestUIHandle(Entity selected, const glm::vec2 &p) {
  if (!CanEditUIRect(selected))
    return 0;
  const UIScreenRect &r = *m_CurrentScene->GetUIRect(selected.GetUUID());
  const float tol = 6.0f * CanvasUnitsPerScreenPixel();

  // Grabbing anywhere along an edge works, like Unity. Corners win where two edges meet.
  const bool inX = p.x >= r.Min.x - tol && p.x <= r.Max.x + tol;
  const bool inY = p.y >= r.Min.y - tol && p.y <= r.Max.y + tol;
  int edges = 0;
  if (inY && std::abs(p.x - r.Min.x) <= tol) edges |= UIEdge_Left;
  else if (inY && std::abs(p.x - r.Max.x) <= tol) edges |= UIEdge_Right;
  if (inX && std::abs(p.y - r.Min.y) <= tol) edges |= UIEdge_Bottom;
  else if (inX && std::abs(p.y - r.Max.y) <= tol) edges |= UIEdge_Top;
  return edges;
}

void EditorLayer::BeginUIDrag(Entity selected) {
  m_UIDrag = {};
  if (!CanEditUIRect(selected))
    return;

  glm::vec2 p;
  if (!MouseToCanvas(p))
    return;

  m_UIDrag.Active = true;
  m_UIDrag.Entity = selected.GetUUID();
  m_UIDrag.StartCanvas = p;
  m_UIDrag.StartPosition = selected.GetComponent<RectTransformComponent>().Position;
  m_UIDrag.StartRect = *m_CurrentScene->GetUIRect(selected.GetUUID());
  if (const UIScreenRect *pr = FindParentUIRect(selected)) {
    m_UIDrag.ParentRect = *pr;
    m_UIDrag.HasParent = true;
  }
  m_UIDrag.Scale = m_CurrentScene->GetUIScale(selected.GetUUID());
}

bool EditorLayer::BeginUIResize(Entity selected, int edges) {
  BeginUIDrag(selected);
  if (!m_UIDrag.Active || !m_UIDrag.HasParent) { // resizing needs the parent to map back into
    m_UIDrag = {};
    return false;
  }
  m_UIDrag.Edges = edges;
  return true;
}

namespace {

// Moves `value` onto the nearest target within `threshold`. Returns the shift applied (0 if none)
// and writes the target hit into `snappedTo`.
float SnapToNearest(float value, std::initializer_list<float> targets, float threshold, float &snappedTo) {
  float best = threshold, shift = 0.0f;
  for (float t : targets) {
    const float d = std::abs(t - value);
    if (d <= best) {
      best = d;
      shift = t - value;
      snappedTo = t;
    }
  }
  return shift;
}

// Inverse of Scene's layout (ComputeNodeRect): the Position and Size that produce `rect` inside
// `parent`, for any anchors and pivot.
void RectToTransform(RectTransformComponent &rt, const UIScreenRect &rect, const UIScreenRect &parent,
                     float scale) {
  const glm::vec2 parentSize = parent.Max - parent.Min;
  const glm::vec2 anchorMinPx = parent.Min + rt.AnchorMin * parentSize;
  const glm::vec2 anchorSize = (rt.AnchorMax - rt.AnchorMin) * parentSize;
  const glm::vec2 size = rect.Max - rect.Min;

  rt.Size = (size - anchorSize) / scale;
  rt.Position = (rect.Min + size * rt.Pivot - anchorMinPx - anchorSize * rt.Pivot) / scale;
}

} // namespace

void EditorLayer::UpdateUIDrag() {
  if (!m_UIDrag.Active)
    return;

  Entity e = m_CurrentScene->GetEntityByUUID(m_UIDrag.Entity);
  if (m_SceneState != SceneState::Edit || !e || !e.HasComponent<RectTransformComponent>() ||
      !Input::IsMouseButtonPressed(MouseCode::ButtonLeft)) {
    EndUIDrag();
    return;
  }

  glm::vec2 p;
  if (!MouseToCanvas(p))
    return;

  const glm::vec2 delta = p - m_UIDrag.StartCanvas;
  const bool gridSnap = Input::IsKeyPressed(KeyCode::LeftControl);
  const bool symmetric = Input::IsKeyPressed(KeyCode::LeftAlt) || Input::IsKeyPressed(KeyCode::RightAlt);
  const bool keepAspect = Input::IsKeyPressed(KeyCode::LeftShift) || Input::IsKeyPressed(KeyCode::RightShift);
  const float snapDistance = 8.0f * CanvasUnitsPerScreenPixel();
  const UIScreenRect &parent = m_UIDrag.ParentRect;
  const bool parentSnap = m_UIDrag.HasParent && !gridSnap;

  m_UIDrag.SnapX = m_UIDrag.SnapY = NAN;
  auto &rt = e.GetComponent<RectTransformComponent>();
  const RectTransformComponent before = rt;

  if (m_UIDrag.Edges == 0) {
    // ---- Move ----
    glm::vec2 offset = delta;
    if (parentSnap) {
      // Snap whichever of the rect's edges is closest to a parent edge, per axis.
      const UIScreenRect moved{m_UIDrag.StartRect.Min + delta, m_UIDrag.StartRect.Max + delta};
      float sx = NAN, sy = NAN, sx2 = NAN, sy2 = NAN;
      const float dxMin = SnapToNearest(moved.Min.x, {parent.Min.x, parent.Max.x}, snapDistance, sx);
      const float dxMax = SnapToNearest(moved.Max.x, {parent.Min.x, parent.Max.x}, snapDistance, sx2);
      const float dyMin = SnapToNearest(moved.Min.y, {parent.Min.y, parent.Max.y}, snapDistance, sy);
      const float dyMax = SnapToNearest(moved.Max.y, {parent.Min.y, parent.Max.y}, snapDistance, sy2);

      auto pick = [](float a, float sa, float b, float sb, float &snapped) {
        const bool hasA = !std::isnan(sa), hasB = !std::isnan(sb);
        if (hasA && (!hasB || std::abs(a) <= std::abs(b))) { snapped = sa; return a; }
        if (hasB) { snapped = sb; return b; }
        return 0.0f;
      };
      offset.x += pick(dxMin, sx, dxMax, sx2, m_UIDrag.SnapX);
      offset.y += pick(dyMin, sy, dyMax, sy2, m_UIDrag.SnapY);
    }

    // Position is in unscaled canvas units, so undo the canvas scale.
    glm::vec2 pos = m_UIDrag.StartPosition + offset / m_UIDrag.Scale;
    if (gridSnap) { // snap to a 10-unit grid
      constexpr float grid = 10.0f;
      pos = glm::round(pos / grid) * grid;
    }
    rt.Position = pos;
  } else {
    // ---- Resize ----
    const int edges = m_UIDrag.Edges;
    const UIScreenRect &start = m_UIDrag.StartRect;
    UIScreenRect r = start;
    if (edges & UIEdge_Left)   r.Min.x += delta.x;
    if (edges & UIEdge_Right)  r.Max.x += delta.x;
    if (edges & UIEdge_Bottom) r.Min.y += delta.y;
    if (edges & UIEdge_Top)    r.Max.y += delta.y;

    // Shift on a corner keeps the starting aspect ratio, following the axis that moved most.
    const bool corner = (edges & (UIEdge_Left | UIEdge_Right)) && (edges & (UIEdge_Bottom | UIEdge_Top));
    const glm::vec2 startSize = start.Max - start.Min;
    const bool aspect = keepAspect && corner && startSize.x > 0.0f && startSize.y > 0.0f;
    if (aspect) {
      const float ratio = startSize.x / startSize.y;
      float w = r.Max.x - r.Min.x, h = r.Max.y - r.Min.y;
      if (std::abs(w - startSize.x) / startSize.x >= std::abs(h - startSize.y) / startSize.y)
        h = w / ratio;
      else
        w = h * ratio;
      if (edges & UIEdge_Left)   r.Min.x = r.Max.x - w; else r.Max.x = r.Min.x + w;
      if (edges & UIEdge_Bottom) r.Min.y = r.Max.y - h; else r.Max.y = r.Min.y + h;
    }

    // Snap the edges being dragged to the parent's edges (skipped when it would break the aspect).
    if (parentSnap && !aspect) {
      float sx = NAN, sy = NAN;
      if (edges & UIEdge_Left)   r.Min.x += SnapToNearest(r.Min.x, {parent.Min.x, parent.Max.x}, snapDistance, sx);
      if (edges & UIEdge_Right)  r.Max.x += SnapToNearest(r.Max.x, {parent.Min.x, parent.Max.x}, snapDistance, sx);
      if (edges & UIEdge_Bottom) r.Min.y += SnapToNearest(r.Min.y, {parent.Min.y, parent.Max.y}, snapDistance, sy);
      if (edges & UIEdge_Top)    r.Max.y += SnapToNearest(r.Max.y, {parent.Min.y, parent.Max.y}, snapDistance, sy);
      m_UIDrag.SnapX = sx;
      m_UIDrag.SnapY = sy;
    }

    if (gridSnap) { // 10 unscaled canvas units, like moving
      const float grid = 10.0f * m_UIDrag.Scale;
      if (edges & UIEdge_Left)   r.Min.x = std::round(r.Min.x / grid) * grid;
      if (edges & UIEdge_Right)  r.Max.x = std::round(r.Max.x / grid) * grid;
      if (edges & UIEdge_Bottom) r.Min.y = std::round(r.Min.y / grid) * grid;
      if (edges & UIEdge_Top)    r.Max.y = std::round(r.Max.y / grid) * grid;
    }

    // Alt resizes around the centre: mirror the dragged edges onto the opposite ones.
    if (symmetric) {
      const glm::vec2 c = (start.Min + start.Max) * 0.5f;
      if (edges & UIEdge_Left)   r.Max.x = 2.0f * c.x - r.Min.x;
      if (edges & UIEdge_Right)  r.Min.x = 2.0f * c.x - r.Max.x;
      if (edges & UIEdge_Bottom) r.Max.y = 2.0f * c.y - r.Min.y;
      if (edges & UIEdge_Top)    r.Min.y = 2.0f * c.y - r.Max.y;
    }

    // Don't let an edge cross its opposite; the rect stops at zero size.
    if (edges & UIEdge_Left)   r.Min.x = std::min(r.Min.x, r.Max.x);
    if (edges & UIEdge_Right)  r.Max.x = std::max(r.Max.x, r.Min.x);
    if (edges & UIEdge_Bottom) r.Min.y = std::min(r.Min.y, r.Max.y);
    if (edges & UIEdge_Top)    r.Max.y = std::max(r.Max.y, r.Min.y);
    if (symmetric) {
      if (r.Min.x > r.Max.x) r.Min.x = r.Max.x = (start.Min.x + start.Max.x) * 0.5f;
      if (r.Min.y > r.Max.y) r.Min.y = r.Max.y = (start.Min.y + start.Max.y) * 0.5f;
    }

    RectToTransform(rt, r, parent, m_UIDrag.Scale);
  }

  if (rt.Position == before.Position && rt.Size == before.Size)
    return;

  rt.EditDirty = true;
  if (PrefabManager::TracksOverride(e, /*placement*/ true)) // not for the instance root itself
    rt.PrefabDirty = true;

  m_CurrentScene->MarkDirty();
}

void EditorLayer::UpdateUICursor() {
  int edges = 0;
  if (m_UIDrag.Active) {
    edges = m_UIDrag.Edges;
  } else if (m_SceneViewportPanel.IsHovered() && !ImGuizmo::IsUsing()) {
    Entity selected = m_PanelManager->GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel")->GetSelectedEntity();
    glm::vec2 p;
    if (selected && MouseToCanvas(p))
      edges = HitTestUIHandle(selected, p);
  }
  if (edges == 0)
    return;

  const bool horizontal = edges & (UIEdge_Left | UIEdge_Right);
  const bool vertical = edges & (UIEdge_Bottom | UIEdge_Top);
  ImGuiMouseCursor cursor = ImGuiMouseCursor_ResizeAll;
  if (horizontal && vertical) {
    // Canvas Y is up, so bottom-left/top-right is the "/" diagonal on screen.
    const bool slash = ((edges & UIEdge_Left) && (edges & UIEdge_Bottom)) ||
                       ((edges & UIEdge_Right) && (edges & UIEdge_Top));
    cursor = slash ? ImGuiMouseCursor_ResizeNESW : ImGuiMouseCursor_ResizeNWSE;
  } else if (horizontal) {
    cursor = ImGuiMouseCursor_ResizeEW;
  } else if (vertical) {
    cursor = ImGuiMouseCursor_ResizeNS;
  }
  ImGui::SetMouseCursor(cursor);
}

void EditorLayer::RequestSceneChange(std::function<void()> action) {
  auto am = Project::GetActive()->GetEditorAssetManager();
  if (m_SceneState == SceneState::Edit && m_CurrentSceneHandle && am->IsDirty(m_CurrentSceneHandle)) {
    m_PendingSceneChange = std::move(action);
    m_OpenUnsavedPopup = true;
    return;
  }
  action();
}

void EditorLayer::DrawUnsavedChangesPopup() {
  constexpr const char *kTitle = "Unsaved Changes";
  if (m_OpenUnsavedPopup) {
    ImGui::OpenPopup(kTitle);
    m_OpenUnsavedPopup = false;
  }

  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
  if (!ImGui::BeginPopupModal(kTitle, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove))
    return;

  auto am = Project::GetActive()->GetEditorAssetManager();
  const std::string &name = am->GetMetaData(m_CurrentSceneHandle).AssetName;

  ImGui::Text("'%s' has unsaved changes.", name.c_str());
  ImGui::TextDisabled("Save them before continuing?");
  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();

  // Closing the popup and running the change are separate: the change replaces scenes the panels are
  // drawing from, so it is deferred until this frame's UI is finished.
  auto finish = [&](bool proceed) {
    auto action = std::move(m_PendingSceneChange);
    m_PendingSceneChange = nullptr;
    ImGui::CloseCurrentPopup();
    if (proceed && action)
      Application::Get().SubmitToMainThread(std::move(action));
  };

  const ImVec2 button(100.0f, 0.0f);
  if (ImGui::Button("Save", button)) {
    if (am->SaveAsset(m_CurrentSceneHandle))
      finish(true);
    else
      finish(false); // the failure is already in the console; stay on the current scene
  }
  ImGui::SameLine();
  if (ImGui::Button("Discard", button))
    finish(true);
  ImGui::SameLine();
  if (ImGui::Button("Cancel", button) || ImGui::IsKeyPressed(ImGuiKey_Escape))
    finish(false);

  ImGui::EndPopup();
}

void EditorLayer::ImGuizmoDraw(Entity selectedEntity,
                               const glm::mat4 &cameraProjection,
                               glm::mat4 cameraView) {
  if (!selectedEntity || m_GizmoType == -1 || selectedEntity.HasComponent<RectTransformComponent>()) {
    return;
  }

  // Entity transform
  auto &tc = selectedEntity.GetComponent<TransformComponent>();
  glm::mat4 transform = selectedEntity.GetWorldTransform();

  // Entity Children
  auto &rc = selectedEntity.GetComponent<RelationshipComponent>();

  // Snapping
  bool snap = Input::IsKeyPressed(KeyCode::LeftControl);
  float snapValue = 0.5f; // Snap to 0.5m for translation/scale
  // Snap to 45 degrees for rotation
  if (m_GizmoType == ImGuizmo::OPERATION::ROTATE)
    snapValue = 45.0f;

  float snapValues[3] = {snapValue, snapValue, snapValue};

  ImGuizmo::Manipulate(
      glm::value_ptr(cameraView), glm::value_ptr(cameraProjection),
      (ImGuizmo::OPERATION)m_GizmoType, ImGuizmo::LOCAL,
      glm::value_ptr(transform), nullptr, snap ? snapValues : nullptr);

  if (ImGuizmo::IsUsing()) {
    // 1. Get the parent's world matrix (if a parent exists)
    glm::mat4 parentWorldMatrix = glm::mat4(1.0f);
    if (rc.Parent != 0) {
      Entity parent = m_CurrentScene->GetEntityByUUID(rc.Parent);
      if (parent) {
        parentWorldMatrix = parent.GetWorldTransform();
      }
    }

    // 2. Convert the manipulated World Matrix back into Local Space
    glm::mat4 localMatrix = glm::inverse(parentWorldMatrix) * transform;

    // 3. Decompose the local matrix
    glm::vec3 localPosition, localRotation, localScale;
    Math::DecomposeTransform(localMatrix, localPosition, localRotation,
                             localScale);

    // 4. Update your local component fields safely using your delta rotation
    // trick
    glm::vec3 deltaRotation = localRotation - tc.LocalRotation;
    tc.LocalPosition = localPosition;
    tc.LocalRotation += deltaRotation;
    tc.LocalScale = localScale;

    m_CurrentScene->MarkDirty();
  }
}

void EditorLayer::OnUpdateEditor(Time deltaTime) {
  if (m_SceneViewportPanel.IsActive()) {
    if (m_SceneViewportPanel.FramebufferResized()) {
      m_EditorCamera.SetViewportSize((float)m_SceneViewportPanel.GetWidth(),
                                     (float)m_SceneViewportPanel.GetHeight());
    }

    m_EditorCamera.AllowEvents(!ImGuizmo::IsUsing() && !m_BlockMouseEvents && !m_UIDrag.Active);
    m_EditorCamera.OnUpdate(deltaTime);

    UpdateUIDrag();

    m_SceneViewportPanel.BindFramebuffer();

    if (!m_LoadedPrefab)
      RenderCommand::Clear({0.1, 0.1, 0.12, 1.0});
    else
      RenderCommand::Clear({0.1, 0.17, 0.3, 1.0});

    m_SceneViewportPanel.ClearFramebufferAttachment(1, -1);

    m_CurrentScene->OnUpdateEditor(deltaTime, m_EditorCamera);

    auto [mx, my] = ImGui::GetMousePos();
    const glm::vec2 *viewportBounds = m_SceneViewportPanel.GetPanelBounds();
    mx -= viewportBounds[0].x;
    my -= viewportBounds[0].y;
    glm::vec2 viewportSize = viewportBounds[1] - viewportBounds[0];
    my = viewportSize.y - my;

    int mouseX = (int)mx;
    int mouseY = (int)my;

    if ((mouseX >= 0 && mouseY >= 0 && mouseX < (int)viewportSize.x &&
         mouseY < (int)viewportSize.y)) {
      int pixelData = m_SceneViewportPanel.ReadPixelData(1, mouseX, mouseY);
      m_HoveredEntity = pixelData == -1 ? Entity()
                                        : Entity((entt::entity)pixelData,
                                                 m_CurrentScene.get());
    }

    OnOverlayRender();

    m_SceneViewportPanel.UnbindFramebuffer();
  }
}

void EditorLayer::OnUpdateMainCameraPreview(Time deltaTime) {
  if (m_SceneCameraPanel.IsActive()) {
    m_SceneCameraPanel.FramebufferResized();

    m_SceneCameraPanel.BindFramebuffer();
    RenderCommand::Clear({0.1, 0.1, 0.1, 1.0});
    m_CurrentScene->OnUpdateMainCameraPreview(
        deltaTime, {(float)m_SceneCameraPanel.GetWidth(), (float)m_SceneCameraPanel.GetHeight()});
    m_SceneCameraPanel.UnbindFramebuffer();
  }
}
void EditorLayer::PushUIInput(SceneViewportPanel &panel) {
  if (!m_CurrentScene->IsRunning())
    return;

  UIInputFrame f;

  const glm::vec2 *b = panel.GetPanelBounds();           // screen-space min/max of the image
  const glm::vec2 panelSize = b[1] - b[0];
  const glm::vec2 fb{(float)panel.GetWidth(), (float)panel.GetHeight()};

  if (panelSize.x > 0.0f && panelSize.y > 0.0f) {
    const ImVec2 m = ImGui::GetMousePos();
    glm::vec2 local{m.x - b[0].x, m.y - b[0].y};
    const bool inside = local.x >= 0 && local.y >= 0 && local.x <= panelSize.x && local.y <= panelSize.y;

    local *= fb / panelSize;                             // panel pixels -> framebuffer pixels
    f.PointerValid = inside && panel.IsHovered();
    f.PointerPos = {local.x, fb.y - local.y};            // flip to Y-up
  }

  // Held state is sent even when outside, so presses that start outside get ignored
  // and drags that leave the view keep working.
  f.Buttons = {ImGui::IsMouseDown(0), ImGui::IsMouseDown(1), ImGui::IsMouseDown(2)};

  f.Scroll = f.PointerValid ? glm::vec2(Input::GetMouseXOffset(), Input::GetMouseYOffset()) : glm::vec2(0.0f);

  if (panel.IsFocused()) {
    if (Input::IsKeyPressed(KeyCode::Up))    f.Move = UINavDirection::Up;
    if (Input::IsKeyPressed(KeyCode::Down))  f.Move = UINavDirection::Down;
    if (Input::IsKeyPressed(KeyCode::Left))  f.Move = UINavDirection::Left;
    if (Input::IsKeyPressed(KeyCode::Right)) f.Move = UINavDirection::Right;
    f.Submit  = Input::IsKeyPressed(KeyCode::Enter);
    f.Cancel  = Input::IsKeyPressed(KeyCode::Escape);
    f.TabNext = Input::IsKeyPressed(KeyCombo(KeyCode::Tab));
    f.TabPrev = Input::IsKeyPressed(KeyCombo(KeyMod::Shift, KeyCode::Tab));
  }

  m_CurrentScene->SetUIInput(f);
}

void EditorLayer::OnUpdateRuntime(Time deltaTime) {
  if (m_SceneCameraPanel.IsActive()) {
    m_SceneCameraPanel.FramebufferResized();
    PushUIInput(m_SceneCameraPanel);

    m_SceneCameraPanel.BindFramebuffer();
    RenderCommand::Clear({0.1, 0.1, 0.1, 1.0});
    m_CurrentScene->OnUpdateRuntime(deltaTime, {(float)m_SceneCameraPanel.GetWidth(), (float)m_SceneCameraPanel.GetHeight()});

    m_SceneCameraPanel.UnbindFramebuffer();
  } else if (m_SceneViewportPanel.IsActive()) {
    m_SceneViewportPanel.BindFramebuffer();
    PushUIInput(m_SceneViewportPanel);

    RenderCommand::Clear({0.1, 0.1, 0.1, 1.0});

    m_CurrentScene->OnUpdateRuntime(deltaTime);

    m_SceneViewportPanel.UnbindFramebuffer();
  }
}

void EditorLayer::OnUpdateSimulation(Time deltaTime) {
  if (m_SceneViewportPanel.IsActive()) {
    if (m_SceneViewportPanel.FramebufferResized()) {
      m_EditorCamera.SetViewportSize((float)m_SceneViewportPanel.GetWidth(),
                                     (float)m_SceneViewportPanel.GetHeight());
    }

    m_EditorCamera.AllowEvents(!ImGuizmo::IsUsing() && !m_BlockMouseEvents && !m_UIDrag.Active);

    m_EditorCamera.OnUpdate(deltaTime);

    m_SceneViewportPanel.BindFramebuffer();

    RenderCommand::Clear({0.1, 0.1, 0.1, 1.0});
    m_SceneViewportPanel.ClearFramebufferAttachment(1, -1);

    m_SimulationScene->OnUpdateSimulation(deltaTime, m_EditorCamera);

    auto [mx, my] = ImGui::GetMousePos();
    const glm::vec2 *viewportBounds = m_SceneViewportPanel.GetPanelBounds();
    mx -= viewportBounds[0].x;
    my -= viewportBounds[0].y;
    glm::vec2 viewportSize = viewportBounds[1] - viewportBounds[0];
    my = viewportSize.y - my;

    int mouseX = (int)mx;
    int mouseY = (int)my;

    if ((mouseX >= 0 && mouseY >= 0 && mouseX < (int)viewportSize.x &&
         mouseY < (int)viewportSize.y)) {
      int pixelData = m_SceneViewportPanel.ReadPixelData(1, mouseX, mouseY);
      m_HoveredEntity = pixelData == -1 ? Entity()
                                        : Entity((entt::entity)pixelData,
                                                 m_CurrentScene.get());
    }
    m_SceneViewportPanel.UnbindFramebuffer();

    if (m_SceneCameraPanel.IsActive()) {
      m_SceneCameraPanel.BindFramebuffer();

      RenderCommand::Clear({0.1, 0.1, 0.1, 1.0});
      m_SceneCameraPanel.ClearFramebufferAttachment(1, -1);
      m_SimulationScene->OnUpdateMainCameraPreview(deltaTime);
      m_SceneCameraPanel.UnbindFramebuffer();
    }
  }
}

void EditorLayer::UI_Viewport() {
  if (m_SceneViewportPanel.IsActive()) {
    ImGui::Begin("Viewport");
    m_SceneViewportPanel.OnImGuiRender();
    if (ImGui::BeginDragDropTarget()) {
      if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload("ASSET_BROWSER_ITEM")) {
        const char* raw_str = static_cast<const char*>(payload->Data);
        size_t len = static_cast<size_t>(payload->DataSize);
        if (len > 0 && raw_str[len - 1] == '\0') {
          --len;
        }
        std::string_view sv(raw_str, len);
        unsigned long value = 0;

        bool isAsset = false;
        auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), value);
        if (ec == std::errc())
          isAsset = true;
        if (isAsset) {
          AssetHandle handle = value;
          const AssetType type = AssetManager::GetAssetType(handle);

          switch (type) {
            case AssetType::Scene: {
              RequestSceneChange([this, handle] { OpenScene(handle); });
              break;
            }
            case AssetType::Texture2D: {
              if (m_HoveredEntity &&
                m_HoveredEntity.HasComponent<SpriteRendererComponent>())
                m_HoveredEntity.GetComponent<SpriteRendererComponent>().Texture =
                  handle;
              break;
            }
            case AssetType::Prefab: {
              m_CurrentScene->InstantiatePrefab(handle);
              break;
            }
            default:
              break;
          }
        }
      }
      ImGui::EndDragDropTarget();
    }
    UI_Gizmos();
    ImGui::End();
  }

  if (m_SceneCameraPanel.IsActive()) {
    ImGui::Begin("Main Camera (preview)");
    m_SceneCameraPanel.OnImGuiRender();
    ImGui::End();
  }
}

void EditorLayer::UI_Gizmos() {
  UpdateUICursor();

  Entity selectedEntity =
      m_PanelManager->GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel")
          ->GetSelectedEntity();
  if (selectedEntity && m_GizmoType != -1) {
    auto &stateComponent = selectedEntity.GetComponent<ObjectStateComponent>();

    if (stateComponent.Locked)
      return;

    ImGuizmo::SetOrthographic(false);
    ImGuizmo::SetDrawlist();

    const glm::vec2 *viewportBounds = m_SceneViewportPanel.GetPanelBounds();

    ImGuizmo::SetRect(viewportBounds[0].x, viewportBounds[0].y,
                      viewportBounds[1].x - viewportBounds[0].x,
                      viewportBounds[1].y - viewportBounds[0].y);

    // Camera

    {
      const glm::mat4 &cameraProjection = m_EditorCamera.GetProjection();
      glm::mat4 cameraView = m_EditorCamera.GetViewMatrix();
      ImGuizmoDraw(selectedEntity, cameraProjection, cameraView);
    }
  }
}

void EditorLayer::UI_Toolbar() {
  if (m_LoadedPrefab)
    return;

  ImGuiWindowClass tabWindowClass;
  tabWindowClass.DockNodeFlagsOverrideSet =
      ImGuiDockNodeFlags_NoTabBar | ImGuiDockNodeFlags_NoResizeFlagsMask_;
  ImGui::SetNextWindowClass(&tabWindowClass);

  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 2});
  ImGui::PushStyleVar(ImGuiStyleVar_ItemInnerSpacing, {0, 0});
  ImGuiWindowFlags tabStyle = ImGuiWindowFlags_NoDecoration |
                              ImGuiWindowFlags_NoScrollbar |
                              ImGuiWindowFlags_NoScrollWithMouse;

  ImGui::Begin("##toolbar", nullptr, tabStyle);
  {

    float size = ImGui::GetWindowHeight() - 4.f;
    Ref<Texture2D> runtimeIcon = m_SceneState == SceneState::Play
                                     ? IconManager::GetIcon("Stop-Runtime")
                                     : IconManager::GetIcon("Start-Runtime");
    Ref<Texture2D> pauseIcon;
    if (m_SceneState == SceneState::Edit)
      pauseIcon = m_IsScenePaused
                      ? IconManager::GetIcon("Pause-Runtime-Selected")
                      : IconManager::GetIcon("Pause-Runtime");
    else if (m_SceneState == SceneState::Play)
      pauseIcon = m_IsScenePaused ? IconManager::GetIcon("NextFrame-Runtime")
                                  : IconManager::GetIcon("Pause-Runtime");
    else if (m_SceneState == SceneState::Simulate)
      pauseIcon = m_IsScenePaused
                      ? IconManager::GetIcon("Pause-Runtime-Selected")
                      : IconManager::GetIcon(
                            "Pause-Runtime"); // TODO: Disable the play & pause
                                              // buttons during simulation

    Ref<Texture2D> simulationIcon =
        m_SceneState == SceneState::Simulate
            ? IconManager::GetIcon("Stop-Runtime")
            : IconManager::GetIcon("Start-Simulation");

    ImGui::SetCursorPosX(
        (ImGui::GetWindowContentRegionMax().x * 0.5f - (size * 0.5f)));
    if (ImGui::ImageButton("##PLAY",
                           (ImTextureID)(uint64_t)runtimeIcon->GetRendererID(),
                           ImVec2(size * 1.403f, size), {0, 0}, {1, 1})) {
      if (m_SceneState == SceneState::Edit)
        OnScenePlay();
      else if (m_SceneState == SceneState::Play)
        OnSceneStop();
    }
    ImGui::SameLine();
    if (ImGui::ImageButton("##PAUSE",
                           (ImTextureID)(uint64_t)pauseIcon->GetRendererID(),
                           ImVec2(size * 1.403f, size), {1, 0}, {0, 1})) {
      if (m_SceneState == SceneState::Edit) {
        m_IsScenePaused = !m_IsScenePaused;
        OnScenePause(m_IsScenePaused);
      } else if (m_SceneState == SceneState::Play) {
        m_IsScenePaused = !m_IsScenePaused;
        OnScenePause(m_IsScenePaused);
      }
    }
    ImGui::SameLine();
    if (ImGui::ImageButton(
            "##SIMULATE",
            (ImTextureID)(uint64_t)simulationIcon->GetRendererID(),
            ImVec2(size * 1.403f, size), {0, 0}, {1, 1})) {
      if (m_SceneState == SceneState::Edit)
        OnSceneSimulateStart();
      else if (m_SceneState == SceneState::Simulate)
        OnSceneSimulateStop();
    }

    ImGui::PopStyleVar(2);
  }
  ImGui::End();
}

void EditorLayer::UI_MenuBar() {
  if (ImGui::BeginMenuBar()) {
    if (ImGui::BeginMenu("File")) {
      if (ImGui::MenuItem("Save", "Ctrl+S")) {
        SaveScene();
        SaveProject();
      }

      ImGui::EndMenu();
    }

    if (ImGui::BeginMenu("Scene")) {
      const char *runtimeText =
          m_SceneState == SceneState::Edit ? "Start Runtime" : "Stop Runtime";
      if (ImGui::MenuItem(runtimeText, "Ctrl+F5"))
        m_SceneState == SceneState::Edit ? OnScenePlay() : OnSceneStop();

      if (ImGui::MenuItem("Simulate Runtime", "Ctrl+F7"))
        m_SceneState == SceneState::Edit ? OnSceneSimulateStart()
                                         : OnSceneSimulateStop();

      ImGui::EndMenu();
    }
    ImGui::EndMenuBar();
  }
}

void EditorLayer::SetEditorScene(AssetHandle handle, const Ref<Scene> &scene,
                                 bool isPrefab) {
  m_EditorScene = scene;
  m_EditorScene->SetPrefabScene(isPrefab);
  m_EditorScene->OnViewportResize(m_SceneViewportPanel.GetWidth(), m_SceneViewportPanel.GetHeight());

  m_PanelManager->SetSceneContext(m_EditorScene);
  m_SceneViewportPanel.SetContext(m_EditorScene);
  m_SceneCameraPanel.SetContext(m_EditorScene);
  ScriptEngine::GetMutable().SetSceneContext(m_EditorScene);
  m_CurrentScene = m_EditorScene;
  m_CurrentSceneHandle = handle;

  // Edits happen on this copy, so it is what the asset manager must save and check for dirt.
  Project::GetActive()->GetEditorAssetManager()->SetWorkingCopy(handle, m_EditorScene);
}

void EditorLayer::SaveSceneAs() {
  CE_PROFILE_FUNCTION();

  if (m_SceneState != SceneState::Edit)
    return;

  m_EditorScenePath = FileDialog::SaveFile({{"CatEngine Scene", "catscene"}});
  if (!m_EditorScenePath.empty())
    SaveScene();
}

void EditorLayer::SaveScene() {
  CE_PROFILE_FUNCTION();

  if (m_SceneState != SceneState::Edit)
    return;

  if (!AssetManager::IsAssetHandleValid(m_CurrentSceneHandle)) {
    CE_API_WARN("Failed to find valid asset handle for current scene!");
    return;
  }

  auto sceneMetaData = Project::GetActive()->GetEditorAssetManager()->GetMetaData(m_CurrentSceneHandle);
  auto absPath = std::filesystem::absolute(Project::GetAssetDirectory() / sceneMetaData.SourceFilePath);
  CE_API_WARN("Attempting to save at {}", absPath.generic_string());

  Project::GetActive()->GetEditorAssetManager()->SaveAsset(m_CurrentSceneHandle);
}

void EditorLayer::NewSampleScene(const std::filesystem::path &loadPath) {
  CE_PROFILE_FUNCTION();

  std::filesystem::path sampleScenePath = std::filesystem::absolute(Application::Get().GetMainPath() / "Resources/Samples/SampleScene2D.catscene");
  std::filesystem::path newSourcePath = loadPath / "SampleScene2D.catscene";
  int i = 1;
  while (std::filesystem::exists(newSourcePath)) {
    std::string fileName = newSourcePath.filename();
    std::string extension = newSourcePath.extension();
    newSourcePath = newSourcePath.parent_path();

    fileName = fileName.erase(fileName.find('.'));
    newSourcePath = newSourcePath / (fileName + std::to_string(i) + extension);
  }

  std::filesystem::copy(sampleScenePath, newSourcePath);

  auto sceneHandle = Project::GetActive()->GetEditorAssetManager()->ImportNewAsset(newSourcePath);

  auto assetManager = Project::GetActive()->GetEditorAssetManager();
  Ref<Scene> readOnlyScene = AssetManager::GetAsset<Scene>(sceneHandle);
  Ref<Scene> newScene = CreateRef<Scene>();
  readOnlyScene->CopyTo(newScene);   // CopyTo sets the handle and clears dirty, so register after it
  Project::GetActive()->OpenScene(sceneHandle);
  SetEditorScene(sceneHandle, newScene, false);
  m_EditorScenePath = Project::GetAssetDirectory() / assetManager->GetSourceFilePath(sceneHandle);
}

void EditorLayer::NewEmptyScene(const std::filesystem::path &loadPath) {
  CE_PROFILE_FUNCTION();

  std::filesystem::path sampleScenePath = std::filesystem::absolute(Application::Get().GetMainPath() / "Resources/Samples/EmptyScene2D.catscene");
  std::filesystem::path newSourcePath = loadPath / "EmptyScene2D.catscene";
  int i = 1;
  while (std::filesystem::exists(newSourcePath)) {
    std::string fileName = newSourcePath.filename();
    std::string extension = newSourcePath.extension();
    newSourcePath = newSourcePath.parent_path();

    fileName = fileName.erase(fileName.find('.'));
    newSourcePath = newSourcePath / (fileName + std::to_string(i) + extension);
  }

  std::filesystem::copy(sampleScenePath, newSourcePath);

  auto sceneHandle = Project::GetActive()->GetEditorAssetManager()->ImportNewAsset(newSourcePath);


  auto assetManager = Project::GetActive()->GetEditorAssetManager();
  Ref<Scene> readOnlyScene = AssetManager::GetAsset<Scene>(sceneHandle);
  Ref<Scene> newScene = CreateRef<Scene>();
  readOnlyScene->CopyTo(newScene);   // CopyTo sets the handle and clears dirty, so register after it
  Project::GetActive()->OpenScene(sceneHandle);
  SetEditorScene(sceneHandle, newScene, false);
  m_EditorScenePath = Project::GetAssetDirectory() / assetManager->GetSourceFilePath(sceneHandle);
}

void EditorLayer::OpenScene(const AssetHandle &handle) {
  CE_PROFILE_FUNCTION();
  auto assetManager = Project::GetActive()->GetEditorAssetManager();
  if (!AssetManager::IsAssetHandleValid(handle)) {
    CE_API_ERROR("Scene Asset Handle is Invalid!");
    auto console = m_PanelManager->GetPanel<ConsolePanel>("ConsolePanel");
    console->WriteError("Scene Asset Handle: " + std::to_string(handle) + " is invalid!");
    return;
  }

  Ref<Scene> readOnlyScene = nullptr;
  Ref<Asset> asset = Project::GetActive()->GetEditorAssetManager()->GetAsset(handle);
  switch (asset->GetType()) {
    case AssetType::Scene: {
      readOnlyScene = (Ref<Scene> &)asset;
      m_LoadedPrefab = nullptr;
      m_SceneCameraPanel.SetActive(true);
      break;
    }
    case AssetType::Prefab: {
      Ref<Prefab> prefab = (Ref<Prefab> &)asset;
      readOnlyScene = prefab->GetScene();
      m_LoadedPrefab = prefab;
      m_SceneCameraPanel.SetActive(false);
      break;
    }
    default:
      return;
  }

  Ref<Scene> newScene = CreateRef<Scene>();
  readOnlyScene->CopyTo(newScene);   // CopyTo sets the handle and clears dirty, so register after it
  Project::GetActive()->OpenScene(handle);
  SetEditorScene(handle, newScene, m_LoadedPrefab != nullptr);
  m_EditorScenePath = Project::GetAssetDirectory() / assetManager->GetSourceFilePath(handle);
}


void EditorLayer::OpenPreviousScene() {
  auto &scenes = Project::GetOpenScenes();
  if (scenes.empty()) {
    NewEmptyScene(Project::GetAssetDirectory());
    return;
  }

  auto &handle = scenes.at(scenes.size() - 1);
  OpenScene(handle);
}

void EditorLayer::SaveProject() {
  Project::Save(m_CurrentProjectPath);
}

void EditorLayer::OpenProject() {
  std::filesystem::path filePath =
      FileDialog::OpenFile({{"CatEngine Project", "catproj"}});
  if (!filePath.empty()) {
    OpenProject(filePath);
  } else {
    NewProject();
  }
}

void EditorLayer::OpenProject(const std::filesystem::path &filePath) {
  if (filePath.extension().string() != ".catproj") {
    CE_CLI_WARN("Could not load {0} - Not a project file!",
                filePath.filename().string());
    return;
  }
  if (Project::Load(filePath)) {
    m_CurrentProjectPath = filePath;
    m_ProjectActive = true;
    Ref<AssetBrowserPanel> assetBrowser = m_PanelManager->GetPanel<AssetBrowserPanel>("AssetBrowserPanel");
    assetBrowser->SetCurrentDirectory(Project::GetConfig().LastLoadedAssetPath);
    auto &scenes = Project::GetConfig().OpenScenes;
    // We store scenes from most oldest to newest
    if (!scenes.empty()) {
      auto startScenePath = scenes.at(scenes.size() - 1);
      if (AssetManager::IsAssetHandleValid(startScenePath))
        OpenScene(startScenePath);
    } else {
      NewSampleScene(Project::GetAssetDirectory());
    }
    ScriptEngine::GetMutable().Init();
  }
}

void EditorLayer::NewProject() { Project::New(); }

void EditorLayer::OnScenePlay() {
  CE_PROFILE_FUNCTION();

  EndUIDrag();

  m_SceneState = SceneState::Play;

  m_RuntimeScene = CreateRef<Scene>();

  m_EditorScene->CopyTo(m_RuntimeScene);

  m_PanelManager->SetSceneContext(m_RuntimeScene);

  m_SceneViewportPanel.SetContext(m_RuntimeScene);
  m_SceneCameraPanel.SetContext(m_RuntimeScene);
  ScriptEngine::GetMutable().SetSceneContext(m_RuntimeScene);

  m_RuntimeScene->OnRuntimeStart();

  if (m_IsScenePaused)
    m_RuntimeScene->OnPauseStart();

  m_CurrentScene = m_RuntimeScene;
}

void EditorLayer::OnScenePause(bool isPaused) {

  if (m_SceneState == SceneState::Edit)
    return;

  if (isPaused)
    m_CurrentScene->OnPauseStart();
  else
    m_CurrentScene->OnPauseStop();
}

void EditorLayer::OnSceneStop() {
  CE_PROFILE_FUNCTION();

  m_SceneState = SceneState::Edit;
  m_RuntimeScene->OnRuntimeStop();
  m_RuntimeScene = nullptr;

  m_PanelManager->SetSceneContext(m_EditorScene);

  m_SceneViewportPanel.SetContext(m_EditorScene);
  m_SceneCameraPanel.SetContext(m_EditorScene);
  ScriptEngine::GetMutable().SetSceneContext(m_EditorScene);

  m_CurrentScene = m_EditorScene;
}

void EditorLayer::OnSceneSimulateStart() {
  CE_PROFILE_FUNCTION();

  m_SceneState = SceneState::Simulate;

  m_SimulationScene = CreateRef<Scene>();

  m_EditorScene->CopyTo(m_SimulationScene);

  m_PanelManager->SetSceneContext(m_SimulationScene);

  m_SceneViewportPanel.SetContext(m_SimulationScene);
  m_SceneCameraPanel.SetContext(m_SimulationScene);
  ScriptEngine::GetMutable().SetSceneContext(m_SimulationScene);
  m_SimulationScene->OnSimulationStart();
  m_CurrentScene = m_SimulationScene;
}

void EditorLayer::OnSceneSimulateStop() {
  CE_PROFILE_FUNCTION();

  m_SceneState = SceneState::Edit;
  m_SimulationScene->OnSimulationStop();

  m_SimulationScene = nullptr;

  m_PanelManager->SetSceneContext(m_EditorScene);

  m_SceneViewportPanel.SetContext(m_EditorScene);
  m_SceneCameraPanel.SetContext(m_EditorScene);
  ScriptEngine::GetMutable().SetSceneContext(m_EditorScene);
  m_CurrentScene = m_EditorScene;
}

void EditorLayer::DuplicateEntity() {
  CE_PROFILE_FUNCTION();

  Entity entity = {};
  Entity selectedEntity =
      m_PanelManager->GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel")
          ->GetSelectedEntity();
  if (entity) {
    m_CurrentScene->DuplicateEntity(entity);
  }
}
void EditorLayer::DeleteEntity() {
  CE_PROFILE_FUNCTION();

  Entity entity = {};
  Entity selectedEntity =
      m_PanelManager->GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel")
          ->GetSelectedEntity();
  if (entity) {
    m_CurrentScene->DeleteEntity(entity);
    // m_SceneHierarchyPanel.SetSelectedEntity();
  }
}
void EditorLayer::CopyEntity() {
  CE_PROFILE_FUNCTION();

  Entity entity = {};
  Entity selectedEntity =
      m_PanelManager->GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel")
          ->GetSelectedEntity();
  if (entity) {
    m_CopiedEntity = entity;
  }
}
void EditorLayer::PasteEntity() {
  CE_PROFILE_FUNCTION();

  if (m_CopiedEntity) {
    // TODO : Make it to where entity doesn't need to exist
    Entity pastedEntity = m_CurrentScene->PasteEntity(m_CopiedEntity);
    // m_SceneHierarchyPanel.SetSelectedEntity(pastedEntity);
  }
}

void EditorLayer::OnEvent(Event &e) {
  EventDispatcher dispatcher(e);
  m_EditorCamera.OnEvent(e);
  dispatcher.Dispatch<WindowResizeEvent>(
      BIND_EVENT_FN(EditorLayer::OnWindowResize));
  dispatcher.Dispatch<KeyPressedEvent>(
      BIND_EVENT_FN(EditorLayer::OnKeyPressed));
  dispatcher.Dispatch<MouseButtonPressedEvent>(
      BIND_EVENT_FN(EditorLayer::OnMouseButtonPressed));
  dispatcher.Dispatch<MouseButtonReleasedEvent>(
      BIND_EVENT_FN(EditorLayer::OnMouseButtonReleased));
}

bool EditorLayer::OnWindowResize(WindowResizeEvent &e) {
  Renderer::OnWindowResize(e.GetWidth(), e.GetHeight());

  return false;
}

bool EditorLayer::OnKeyPressed(KeyPressedEvent &e) {

  bool control = Input::IsKeyPressed(KeyCode::LeftControl) ||
                 Input::IsKeyPressed(KeyCode::RightControl);
  bool shift = Input::IsKeyPressed(KeyCode::LeftShift) ||
               Input::IsKeyPressed(KeyCode::RightShift);
  // Shortcuts
  switch (e.GetKeyCode()) {
  case KeyCode::C: {
    if (control && shift) {
    } else if (control)
      CopyEntity();
    break;
  }
  case KeyCode::D: {
    if (control && shift) {
    } else if (control)
      DuplicateEntity();
    break;
  }
  case KeyCode::V: {
    if (control && shift) {
    } else if (control)
      PasteEntity();
    break;
  }
  case KeyCode::S: {
    if (control && shift) {
      SaveSceneAs();
      SaveProject();
    } else if (control) {
      SaveScene();
      SaveProject();
    }
    break;
  }
  case KeyCode::O: {
    if (control) {
      // OpenScene();
      SaveProject();
    }
    break;
  }
  case KeyCode::N: {
      if (control) {
        RequestSceneChange([this, shift] {
          if (shift)
            NewEmptyScene(Project::GetAssetDirectory());
          else
            NewSampleScene(Project::GetAssetDirectory());
        });
      }
    break;
  }
  case KeyCode::F5: {
    if (control)
      m_SceneState == SceneState::Edit ? OnScenePlay() : OnSceneStop();
    break;
  }
  case KeyCode::F7: {
    if (control)
      m_SceneState == SceneState::Edit ? OnSceneSimulateStart()
                                       : OnSceneSimulateStop();
    break;
  }
  case KeyCode::Q: {
    if (!m_BlockKeyboardEvents) // if false, block events
      m_GizmoType = ImGuizmo::OPERATION::BOUNDS;
    break;
  }
  case KeyCode::W: {
    if (!m_BlockKeyboardEvents)
      m_GizmoType = ImGuizmo::OPERATION::TRANSLATE;
    break;
  }
  case KeyCode::E: {
    if (!m_BlockKeyboardEvents)
      m_GizmoType = ImGuizmo::OPERATION::ROTATE;
    break;
  }
  case KeyCode::R: {
    if (!m_BlockKeyboardEvents)
      m_GizmoType = ImGuizmo::OPERATION::SCALE;
    break;
  }
  case KeyCode::Delete: {
    DeleteEntity();
  }
  default:
    break;
  }

  return false;
}

bool EditorLayer::OnMouseButtonPressed(MouseButtonPressedEvent &e) {
  // Never change selection while a UI drag is in progress.
  if (m_UIDrag.Active)
    return false;

  bool alt = Input::IsKeyPressed(KeyCode::LeftAlt) ||
             Input::IsKeyPressed(KeyCode::RightAlt);
  if (Input::IsMouseButtonPressed(MouseCode::ButtonLeft)) {
    if (m_SceneViewportPanel.IsHovered() && !ImGuizmo::IsOver()) {
      // A resize handle on the selected element wins over picking whatever is underneath.
      // Alt is allowed here: Alt+drag resizes around the centre.
      auto hierarchyPanel = m_PanelManager->GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel");
      Entity selected = hierarchyPanel->GetSelectedEntity();
      glm::vec2 handlePoint;
      if (selected && MouseToCanvas(handlePoint))
        if (int edges = HitTestUIHandle(selected, handlePoint); edges && BeginUIResize(selected, edges))
          return false;
    }

    if (m_SceneViewportPanel.IsHovered() && !ImGuizmo::IsOver() && !alt) {
      Entity picked = m_HoveredEntity;

      // UI elements are picked in canvas space, which is exact and has no one-frame lag.
      glm::vec2 canvasPoint{0.0f};
      const bool haveCanvasPoint = m_SceneState == SceneState::Edit && MouseToCanvas(canvasPoint);
      if (haveCanvasPoint) {
        if (Entity ui = m_CurrentScene->PickUI(canvasPoint))
          picked = ui;
      }

      auto hierarchy = m_PanelManager->GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel");
      Entity current = hierarchy->GetSelectedEntity();
      const ImVec2 mouse = ImGui::GetMousePos();

      auto contains = [&](Entity e) {
        const UIScreenRect *r = (haveCanvasPoint && e) ? m_CurrentScene->GetUIRect(e.GetUUID()) : nullptr;
        return r && canvasPoint.x >= r->Min.x && canvasPoint.x <= r->Max.x &&
               canvasPoint.y >= r->Min.y && canvasPoint.y <= r->Max.y;
      };

      // Pressing on the selection (or something inside it) drags the selection. Selecting one
      // level deeper waits for the release, so a press-and-drag never changes what moves.
      if (current && picked && (picked == current || current.IsParentOf(picked))) {
        m_PendingPick = {true, picked.GetUUID(), {mouse.x, mouse.y}};
        if (CanEditUIRect(current) && contains(current))
          BeginUIDrag(current);
        return false;
      }

      // Anything else selects right away (its root, by the drill-down rule), and only what
      // ends up selected can be dragged.
      SelectFromViewport(picked);
      Entity selected = hierarchy->GetSelectedEntity();
      if (CanEditUIRect(selected) && contains(selected))
        BeginUIDrag(selected);
    }
  }

  return false;
}

void EditorLayer::SelectFromViewport(Entity picked) {
  auto hierarchy = m_PanelManager->GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel");
  Entity before = hierarchy->GetSelectedEntity();
  hierarchy->SetSelectedEntity(picked);
  // Re-selecting the same entity would only reset panel state.
  if (hierarchy->GetSelectedEntity() != before)
    m_PanelManager->GetPanel<InspectorPanel>("InspectorPanel")->UpdateEntitySelection();
}

bool EditorLayer::OnMouseButtonReleased(MouseButtonReleasedEvent &e) {
  if (e.GetMouseButton() != MouseCode::ButtonLeft || !m_PendingPick.Active)
    return false;

  const PendingViewportPick pick = m_PendingPick;
  m_PendingPick = {};

  // Moved more than a few pixels: it was a drag of the selection, not a click into it.
  const ImVec2 mouse = ImGui::GetMousePos();
  if (glm::length(glm::vec2(mouse.x, mouse.y) - pick.PressScreen) > 4.0f)
    return false;

  if (Entity picked = m_CurrentScene->GetEntityByUUID(pick.Entity))
    SelectFromViewport(picked);
  return false;
}

} // namespace CatEngine
