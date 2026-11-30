#pragma once

#include "CatEngine.h"

#include "CatEngine/Prefab/Prefab.h"
#include "imgui.h"

#include "Panels/SceneViewportPanel.h"

#include "CatEngine/Editor/EditorHistory.h"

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
  void UI_StatusBar();
  void UI_ViewportOverlay(); // compass (top right) + the tool sidebar (left)
  void UI_ViewportToolbar();

  // ---- Viewport tools (Unity's Q/W/E/R/T) ----
  enum class ViewportTool { Hand, Move, Rotate, Scale, Rect };
  void SetViewportTool(ViewportTool tool);
  ViewportTool m_Tool = ViewportTool::Move;
  // The strip can be dragged around the viewport (offset from its top-left corner).
  glm::vec2 m_ToolbarOffset{0.0f};
  // Selecting UI switches to the Rect tool; selecting something else switches back, unless the
  // user picked a tool themselves in between.
  void UpdateToolForSelection();
  UUID m_ToolSelection = 0;
  bool m_ToolAutoRect = false;
  ViewportTool m_ToolBeforeAutoRect = ViewportTool::Move;
  bool m_GizmoWorldSpace = false;
  bool m_SnapEnabled = false; // Ctrl inverts it while dragging
  float m_SnapMove = 0.5f, m_SnapRotate = 45.0f, m_SnapScale = 0.1f;

  // ---- Camera navigation: right-drag looks + WASDQE flies, middle-drag / Hand tool pans ----
  void UpdateEditorCameraInput(float dt);
  bool m_CameraNavigating = false; // pauses the camera's own orbit/zoom input meanwhile
  bool m_HandPanning = false;
  glm::vec2 m_LastMouse{0.0f};
  // Set by F: right-drag then orbits the framed item (Shift+right-drag still turns in place).
  // Any move away (WASD, panning, recentering) ends it.
  bool m_OrbitFocus = false;

  // ---- 2D / 3D view mode: which plane the editor grid lies on (XY / XZ) ----
  enum class ViewMode { Mode2D, Mode3D };
  ViewMode m_ViewMode = ViewMode::Mode2D;
  void SetViewMode(ViewMode mode, bool snapCamera = true);
  void DrawEditorGrid();
  // A right *click* (no drag) cancels the orbit; a right drag orbits.
  glm::vec2 m_RightPressPos{0.0f};
  bool m_RightDragged = false;

  // ---- Undo / redo ----
  EditorHistory m_History;
  bool m_HistoryBeginPending = false; // the journal starts once a newly opened scene has run a frame
  void PerformUndo(bool redo);

  // ---- Editor camera ----
  // World-space bounds of an entity (and its children): UI rects through the canvas, sprites,
  // circles and colliders by their quads, anything else by its position. False if empty.
  bool ComputeWorldBounds(Entity root, bool includeChildren, glm::vec3 &outMin, glm::vec3 &outMax);
  void FrameEntity(Entity e, bool resetRotation = false);
  void FrameSelection();                                   // F: everything selected
  glm::vec3 GridPoint(const glm::vec3 &p) const;           // p dropped onto the 2D/3D grid plane
  bool MouseOnGrid(glm::vec3 &out);                        // where the cursor's ray meets that plane
  void RecenterCamera();                                   // Home / the overlay button
  void StoreSceneCamera();   // remembers where the camera is for the open scene (not prefabs)
  void RestoreSceneCamera(); // after opening: the saved view, or framed for prefabs
  bool m_FramePrefabPending = false; // a just-opened prefab is framed once its UI is laid out
  bool m_OverlayHovered = false;     // clicks on the overlay don't pick entities
  void UI_Toolbar();
  void UI_MenuBar();
  void UI_HelpPopups();
  bool m_OpenShortcutsPopup = false, m_OpenAboutPopup = false;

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

  // Canvas-space helpers work in the canvas of `uiEntity` (canvases can be on different cameras
  // or in the world, each with its own space).
  bool MouseRay(const glm::vec2 &screen, glm::vec3 &origin, glm::vec3 &dir);
  bool MouseToCanvas(UUID uiEntity, glm::vec2 &out);
  bool ScreenToCanvas(UUID uiEntity, const glm::vec2 &screen, glm::vec2 &out);
  float CanvasUnitsPerScreenPixel(UUID uiEntity); // for screen-constant handle sizes and snap distances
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
  std::vector<UUID> m_Clipboard; // copied entities, by ID (undo recreates handles)

  SceneViewportPanel m_SceneViewportPanel;
  SceneViewportPanel m_SceneCameraPanel;

  int m_GizmoType = -1;

  enum class SceneState { Edit = 0, Play = 1, Simulate = 2, Pause = 3 };
  SceneState m_SceneState = SceneState::Edit;

private:
  static inline EditorLayer *s_Instance = nullptr;
};

} // namespace CatEngine
