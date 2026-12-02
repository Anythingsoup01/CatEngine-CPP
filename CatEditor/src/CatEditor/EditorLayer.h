#pragma once

#include "CatEngine.h"

#include "CatEngine/Prefab/Prefab.h"
#include "imgui.h"

#include "Panels/SceneViewportPanel.h"

#include "CatEngine/Editor/EditorHistory.h"

#include "CatEngine/Editor/PanelManager.h"
#include "CatEngine/Editor/Panels/BuildPanel.h"

namespace CatEngine {
class EditorLayer : public Layer {
  // ---- Viewport tools (Unity's Q/W/E/R/T) ----
  enum class ViewportTool { Hand, Move, Rotate, Scale, Rect };

  // ---- 2D / 3D view mode: which plane the editor grid lies on (XY / XZ) ----
  enum class ViewMode { Mode2D, Mode3D };

  // Which edges of a rect a resize handle moves.
  enum UIEdge : int { UIEdge_Left = 1, UIEdge_Right = 2, UIEdge_Bottom = 4, UIEdge_Top = 8 };

public:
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
  };

  // A press inside the current selection drags it; whether it also selects one level deeper is
  // decided on release, and only if the pointer didn't move (a click, not a drag).
  struct PendingViewportPick {
    bool Active = false;
    UUID Entity = 0;
    glm::vec2 PressScreen{0.0f};
  };

private:
  enum class SceneState { Edit = 0, Play = 1, Simulate = 2, Pause = 3 };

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
  // Ctrl+Shift+N / Ctrl+Shift+O: new / open project. Work with no project open too.
  bool OnProjectShortcut(KeyPressedEvent &e);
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
  void SetViewportTool(ViewportTool tool);
  // Selecting UI switches to the Rect tool; selecting something else switches back, unless the
  // user picked a tool themselves in between.
  void UpdateToolForSelection();

  // ---- Camera navigation: right-drag looks + WASDQE flies, middle-drag / Hand tool pans ----
  void UpdateEditorCameraInput(float dt);
  void SetViewMode(ViewMode mode, bool snapCamera = true);
  void DrawEditorGrid();
  void PerformUndo(bool redo);

  // ---- Editor camera ----
  // World-space bounds of an entity (and its children): UI rects through the canvas, sprites,
  // circles and colliders by their quads, anything else by its position. False if empty.
  bool ComputeWorldBounds(Entity root, bool includeChildren, glm::vec3 &outMin, glm::vec3 &outMax);
  void FrameEntity(Entity e, bool resetRotation = false);
  void FrameSelection();                                   // F: everything selected
  // The selection's top-most non-UI entities (the ones a group move changes), each one's world
  // bounds, and the box around them all. False if there are none.
  bool SelectionGroupBounds(std::vector<std::pair<Entity, std::pair<glm::vec3, glm::vec3>>> &members,
                            glm::vec3 &min, glm::vec3 &max);
  void DrawWireBounds(const glm::vec3 &min, const glm::vec3 &max, const glm::vec4 &color,
                      const glm::mat4 &transform = glm::mat4(1.0f));
  void DrawOrientedBounds(Entity e, const glm::vec4 &color);
  void DrawColliders3D(Entity e);
  void DrawColliders2D(Entity e, bool always);
  void DrawColliderOverlays();
  // Cameras (an icon facing the view; the frustum when selected) and lights (where they shine).
  void DrawComponentGizmos();
  glm::vec3 GridPoint(const glm::vec3 &p) const;           // p dropped onto the 2D/3D grid plane
  bool MouseOnGrid(glm::vec3 &out);                        // where the cursor's ray meets that plane
  void RecenterCamera();                                   // Home / the overlay button
  void StoreSceneCamera();   // remembers where the camera is for the open scene (not prefabs)
  void RestoreSceneCamera(); // after opening: the saved view, or framed for prefabs
  void UI_Toolbar();
  void UI_MenuBar();
  void UI_HelpPopups();
  // Shown instead of the editor while no project is open: open, create, or quit.
  void UI_WelcomeScreen();

  // ---- Scripts extending the editor (CatEngine::Editor in the script core) ----
  void SetupEditorScripting();          // selection / undo / play state for scripts
  void RunEditorUpdate(float dt);       // OnEditorUpdate on every script, in edit mode
  void DrawScriptGizmos();              // OnDrawGizmos(Selected), inside the overlay pass
  void UI_ScriptViewport();             // gizmo labels + OnSceneGUI handles, in the viewport window
  void UI_ScriptMenus();                // CE_MENU_ITEM entries
  void UI_ScriptToolbarButtons();       // CE_TOOLBAR_BUTTON
  void UI_ScriptWindows();              // CE_EDITOR_WINDOW
  bool HandleScriptShortcut(const KeyPressedEvent &e);

  // ---- Dragging a prefab over the scene view ----
  // The prefab is instantiated as soon as it's over the viewport and follows the cursor, so it
  // can be placed by eye; dropping keeps it, leaving removes it.
  void UpdateDragPreview(AssetHandle prefab);
  void EndDragPreview(bool keep);
  void BringWindowToFront(const char *name); // selects its dock tab and focuses it
  // Start-up: keeps each dock node on the tab the layout saved as selected (see the .cpp).
  void KeepSavedTabSelection();
  // While playing: where a script's cursor lock holds the cursor (the game view's centre), and
  // the editor's way out of it (Escape; a click on the game view takes it again).
  void UpdateCursorLock();
  // Window > Layout: the built-in presets and the user's saved layouts.
  bool OnFilesDropped(WindowDropEvent &e); // files / folders dropped from outside: imported
  void UI_LayoutMenu();
  void UI_SaveLayoutPopup();
  void OpenOnlyPanels(const std::vector<std::string> &open);
  void ApplyPresetLayout(const std::string &preset);
  void ApplySavedLayout(const std::string &name);
  void BuildPresetLayout(ImGuiID dockspace, const std::string &preset);
  std::string m_PendingPreset;
  bool m_LayoutNamePopup = false;
  // Playing: a copy of a scene to run, starting it, and changing to another (SceneManager).
  Ref<Scene> MakeRuntimeScene(AssetHandle scene);
  void StartRuntimeScene(const Ref<Scene> &runtime, AssetHandle handle);
  void ChangeRuntimeScene(AssetHandle scene);
  void RunInPlayer(); // the game in CatRuntime, its own window
  void BuildGame(bool pickFolder, bool run); // the Build panel's Build / Build And Run
  bool m_CursorLockEscaped = false;
  int m_GizmoDrawnFrame = -1; // the ImGui frame the transform gizmo was last drawn in // Escape let go of a script's lock (until the game view is clicked)
  void OpenNewInspector();                    // Window > New Inspector

  // Loading-screen planning: the steps loading this scene takes (its entities, and the fonts it
  // uses that aren't baked yet, listed in `fonts`), and baking those fonts as steps.
  size_t PlanSceneLoad(AssetHandle scene, std::vector<AssetHandle> &fonts);
  void PreloadFonts(const std::vector<AssetHandle> &fonts);
  int m_InspectorCount = 1;                   // for naming the next one ("Inspector 2"...)
  void RunScriptCallback(void (*function)()); // a menu/toolbar function, recorded for undo
  bool WorldToScreen(const glm::vec3 &world, glm::vec2 &screen);
  std::vector<std::pair<Entity, ScriptComponent>> ScriptsInScene(); // copied: script code may edit the scene

  void SetEditorScene(AssetHandle handle, const Ref<Scene> &scene, bool isPrefab);

  void SaveSceneAs();
  void SaveScene();

  void SaveProject();

  void OpenProject();
  void OpenProject(const std::filesystem::path &filePath);

  void NewProject();
  // What a new project starts as (CatEditor --new-project <folder> <name> --template 2d|3d|vr):
  // 2D, the 2D sample scene; 3D, a lit 3D scene with physics; VR, the 3D scene on the Vulkan
  // renderer with the OpenXR package, whose XR Rig takes the camera's place once it's in.
  enum class ProjectTemplate { TwoD, ThreeD, VR };
  static bool ParseProjectTemplate(const std::string &name, ProjectTemplate &out);
  void CreateProject(const std::filesystem::path &parent, const std::string &name,
                     ProjectTemplate type = ProjectTemplate::TwoD);
  void NewSampleScene3D(const std::filesystem::path &loadPath);
  void OpenNewSceneFile(const std::filesystem::path &file); // (imported, then opened for editing)
  void PlaceXRRigWhenReady();
  static bool SceneIs3D(const Ref<Scene> &scene); // (its first view: 3D for meshes, 3D physics, 3D lights) // (each frame while a VR project waits for its OpenXR package)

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
  void ApplyScriptCursor(); // the shape scripts asked for (Input::SetCursorShape), over the game

  void DrawUnsavedChangesPopup();

private:
  ViewportTool m_Tool = ViewportTool::Move;
  // The strip can be dragged around the viewport (offset from its top-left corner).
  glm::vec2 m_ToolbarOffset{0.0f};
  UUID m_ToolSelection = 0;
  bool m_ToolAutoRect = false;
  ViewportTool m_ToolBeforeAutoRect = ViewportTool::Move;
  bool m_GizmoWorldSpace = false;
  bool m_SnapEnabled = false; // Ctrl inverts it while dragging
  float m_SnapMove = 0.5f, m_SnapRotate = 45.0f, m_SnapScale = 0.1f;
  bool m_CameraNavigating = false; // pauses the camera's own orbit/zoom input meanwhile
  bool m_HandPanning = false;
  glm::vec2 m_LastMouse{0.0f};
  // Set by F: right-drag then orbits the framed item (Shift+right-drag still turns in place).
  // Any move away (WASD, panning, recentering) ends it.
  bool m_OrbitFocus = false;
  ViewMode m_ViewMode = ViewMode::Mode2D;
  // A right *click* (no drag) cancels the orbit; a right drag orbits.
  glm::vec2 m_RightPressPos{0.0f};
  bool m_RightDragged = false;

  // ---- Undo / redo ----
  EditorHistory m_History;
  bool m_HistoryBeginPending = false; // the journal starts once a newly opened scene has run a frame
  bool m_FramePrefabPending = false; // a just-opened prefab is framed once its UI is laid out
  bool m_OverlayHovered = false;     // clicks on the overlay don't pick entities
  bool m_OpenShortcutsPopup = false, m_OpenAboutPopup = false;
  UIDragState m_UIDrag;
  PendingViewportPick m_PendingPick;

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
  // The command line's --build (see OnAttach).
  struct CommandLineBuild {
    bool Pending = false;
    int Frames = 0;
    std::string Platform, Architecture, Device, Output;
  } m_CommandLineBuild;
  void RunCommandLineBuild();
  void SwitchBuildPlatform(const BuildPanel::Switch &to);
  void ClearCompiledCaches();
  bool CheckBuildPlatformVersion(); // (true: it restarts, to compile everything for the new version)
  bool m_ProjectPromptShown = false; // the Open dialog is offered once at start-up, not every frame
  ProjectTemplate m_NewProjectTemplate = ProjectTemplate::TwoD; // (while a new project opens)
  bool m_PendingXRRig = false;
  bool m_XRRigPlaced = false; // (saved the frame after: the camera's deletion is queued till then)
  int m_PendingXRRigFrames = 0; // (frames since its package went in, waiting for the prefab)

  struct DragPreview {
    UUID Entity = 0;      // the instance following the cursor
    AssetHandle Prefab = 0;
    int LastFrame = -1;   // the last frame it was hovered: older means the drag left
  };
  DragPreview m_DragPreview;

  // Moving a multi-selection: the gizmo sits at the centre of the selection's bounds, fixed for
  // the length of a drag (rotating would otherwise reshape the box and move the pivot).
  glm::mat4 m_GroupPivot{1.0f};
  bool m_GroupDragging = false;

  // Play brings the main camera view to the front ("Focus on Play" in its toolbar); Stop goes
  // back to the scene view. Applied as the windows begin.
  const char *m_FocusWindowPending = nullptr;
  std::unordered_map<ImGuiID, ImGuiID> m_SavedSelectedTabs; // dock node -> its tab saved as selected
  bool m_SavedTabsSettled = false;
  bool m_InitialLayoutChecked = false; // (the first load: no layout saved means the Default preset)
  // What script requirements were last applied for: the scripts' load, and the scene.
  uint64_t m_RequirementsGeneration = 0;
  const Scene *m_RequirementsScene = nullptr;
  bool m_CameraViewOpenedForPlay = false;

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
  SceneState m_SceneState = SceneState::Edit;

  static inline EditorLayer *s_Instance = nullptr;
};

} // namespace CatEngine
