#pragma once

#include "CatEngine.h"

#include "CatEngine/Prefab/Prefab.h"
#include "imgui.h"

#include "Panels/SceneViewportPanel.h"

#include "CatEngine/Editor/PanelManager.h"

namespace CatEngine {
class EditorLayer : public Layer {
public:
  virtual void OnAttach() override;
  virtual void OnDetach() override;

  virtual void OnUpdate(Time deltaTime) override;
  virtual void OnImGuiDraw() override;
  virtual void OnEvent(Event &event) override;

  virtual void NewSampleScene(const std::filesystem::path &loadPath) override;
  virtual void NewEmptyScene(const std::filesystem::path &loadPath) override;

  virtual void OpenScene(const AssetHandle &handle) override;
  virtual void OpenPreviousScene() override;

  virtual void RequestSceneChange(std::function<void()> action) override;
private:
  bool OnWindowResize(WindowResizeEvent &e);
  bool OnKeyPressed(KeyPressedEvent &e);
  bool OnMouseButtonPressed(MouseButtonPressedEvent &e);
  bool OnMouseButtonReleased(MouseButtonReleasedEvent &e);
  void SelectFromViewport(Entity picked); // drill-down selection, see SceneHierarchyPanel::SetSelectedEntity

  void OnUpdateEditor(Time deltaTime);
  void OnUpdateMainCameraPreview(Time deltaTime);

  void PushUIInput(SceneViewportPanel &panel);

  void OnUpdateRuntime(Time deltaTime);
  void OnUpdateSimulation(Time deltaTime);

  void ImGuizmoDraw(Entity selectedEntity, const glm::mat4 &cameraProjection,
                    glm::mat4 cameraView);

  void UI_Viewport();
  void UI_Gizmos();
  void UI_Toolbar();
  void UI_MenuBar();

  void SetEditorScene(AssetHandle handle, const Ref<Scene> &scene, bool isPrefab);

  void SaveSceneAs();
  void SaveScene();


  void SaveProject();

  void OpenProject();
  void OpenProject(const std::filesystem::path &filePath);

  void NewProject();

  void OnScenePlay();
  void OnScenePause(bool isPaused);
  void OnSceneStop();

  void OnSceneSimulateStart();
  void OnSceneSimulateStop();

  void DuplicateEntity();
  void DeleteEntity();
  void CopyEntity();
  void PasteEntity();

  void OnOverlayRender();
  void OnUIOverlay(Entity selectedEntity);

  bool MouseToCanvas(glm::vec2 &out);
  bool ScreenToCanvas(const glm::vec2 &screen, glm::vec2 &out);
  float CanvasUnitsPerScreenPixel();             // for screen-constant handle sizes and snap distances
  const UIScreenRect *FindParentUIRect(Entity e); // the rect this element is laid out in

  bool CanEditUIRect(Entity e);
  int HitTestUIHandle(Entity selected, const glm::vec2 &canvasPoint); // UIEdge mask, 0 = none
  void BeginUIDrag(Entity selected);
  bool BeginUIResize(Entity selected, int edges);
  void UpdateUIDrag();
  void EndUIDrag() { m_UIDrag = {}; }
  void UpdateUICursor(); // resize cursors over handles; call during the ImGui frame

  void DrawUnsavedChangesPopup();

private:

  // Which edges of a rect a resize handle moves.
  enum UIEdge : int { UIEdge_Left = 1, UIEdge_Right = 2, UIEdge_Bottom = 4, UIEdge_Top = 8 };

  struct UIDragState {
    bool Active = false;
    UUID Entity = 0;
    int Edges = 0;                 // 0 = move, otherwise the UIEdge mask being resized
    glm::vec2 StartCanvas{0.0f};   // pointer in canvas pixels at press
    glm::vec2 StartPosition{0.0f}; // RectTransform.Position at press
    UIScreenRect StartRect;        // the element's rect at press, canvas pixels
    UIScreenRect ParentRect;       // the rect it is laid out in
    bool HasParent = false;
    float Scale = 1.0f;

    // Parent edges currently snapped to, for the guide lines. NaN = not snapped.
    float SnapX = NAN, SnapY = NAN;
  } m_UIDrag;

  // A press inside the current selection drags it; whether it also selects one level deeper is
  // decided on release, and only if the pointer didn't move (a click, not a drag).
  struct PendingViewportPick {
    bool Active = false;
    UUID Entity = 0;
    glm::vec2 PressScreen{0.0f};
  } m_PendingPick;

private:
  Scope<PanelManager> m_PanelManager;

  std::filesystem::path m_CurrentProjectPath;
  std::filesystem::path m_EditorScenePath;

  EditorCamera m_EditorCamera;

  bool m_BlockKeyboardEvents = false;
  bool m_BlockMouseEvents = false;

  float m_DeltaTime;

  bool m_MouseInUse = false;
  bool m_MouseInUseFlag = false;
  bool m_IsScenePaused = false;
  bool m_ProjectActive = false;

  Ref<Scene> m_CurrentScene;

  Ref<Scene> m_RuntimeScene;
  Ref<Scene> m_SimulationScene;
  Ref<Scene> m_EditorScene;
  Ref<Prefab> m_LoadedPrefab;

  std::function<void()> m_PendingSceneChange;
  bool m_OpenUnsavedPopup = false;

  AssetHandle m_CurrentSceneHandle = 0;

  Entity m_HoveredEntity;
  Entity m_CopiedEntity;

  SceneViewportPanel m_SceneViewportPanel;
  SceneViewportPanel m_SceneCameraPanel;

  int m_GizmoType = -1;

  enum class SceneState { Edit = 0, Play = 1, Simulate = 2, Pause = 3 };
  SceneState m_SceneState = SceneState::Edit;

private:
  static inline EditorLayer *s_Instance = nullptr;
};

} // namespace CatEngine
