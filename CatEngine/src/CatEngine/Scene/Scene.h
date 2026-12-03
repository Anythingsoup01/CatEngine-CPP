#pragma once

#include <unordered_set>

#include "CatEngine/Animation/AnimatorController.h"
#include "CatEngine/Animation/AvatarIK.h"

#include "UI/EventSystem.h"

#include "Components/UI/UITypes.h"

#include "CatEngine/AssetManager/Asset.h"
#include "CatEngine/AssetManager/Assets/TextureAtlas/TextureAtlas.h"
#include "CatEngine/Core/TimeStep.h"
#include "CatEngine/Core/UUID.h"
#include "CatEngine/Renderer/EditorCamera.h"



#include <entt.hpp>



namespace CatEngine {

class Entity;
class Framebuffer;

struct TextComponent;
struct CanvasComponent;

class Scene : public Asset {
public:
  // Destroyed while running, and going at the end of the frame (its scripts already gone).
  bool IsBeingDeleted(UUID id) const {
    return std::find(m_DeletedEntities.begin(), m_DeletedEntities.end(), id) != m_DeletedEntities.end();
  }
  Scene();
  ~Scene();

  void CopyTo(Ref<Scene> &target);

  Entity CreateEntity(const std::string &name = std::string(), UUID parent = 0);
  Entity CreateEntityWithUUID(UUID uuid, const std::string &name = std::string(), UUID parent = 0);
  Entity CreateCanvas(const std::string &name = std::string(), UUID parent = 0);
  Entity CreatePanel(UUID parent = 0);
  Entity CreateButton(UUID parent = 0);
  Entity CreateText(UUID parent = 0);
  Entity CreateSlider(UUID parent = 0);
  Entity CreateDropdown(UUID parent = 0);
  Entity CreateInputText(UUID parent = 0);
  Entity CreateGridLayout(UUID parent = 0); // a scrolling, masked grid on a dark panel

  void DeleteEntity(Entity entity);

  // Undo/redo only: removes exactly this entity, right now, with none of DeleteEntity's
  // bookkeeping (children, parent links and prefab override records are the caller's job).
  void DestroyEntityRaw(UUID id);
  void SetRootOrder(const std::vector<UUID> &roots); // roots that still exist, in this order

  void SetEntityLocked(Entity entity, bool locked);
  void SetEntityChildLockedRecursive(Entity child, bool parentLocked);

  void SetEntityActive(Entity entity, bool active);
  void ApplyActiveState(Entity entity, bool active); // (physics and OnStart, while playing)
  void SetEntityChildActiveRecursive(Entity child, bool parentActive);

  Entity InstantiatePrefab(const UUID &prefabID, const UUID &parentID = 0);

  void DrawEntityRecursive(Entity e, const glm::mat4 &parentWorldMatrix);

  bool IsOnRenderMask(Entity entity) const; // drawn by the current camera (its render layers)
  // The scene's meshes, lit by its lights (nothing if it has no meshes).
  void Render3D(const glm::mat4 &viewProjection, const glm::vec3 &cameraPosition);

  void OnPauseStart();
  void OnPauseStop();

  void OnRuntimeStart();
  void OnRuntimeStop();

  void OnSimulationStart();
  void OnSimulationStop();

  void OnUpdateEditor(Time ts, EditorCamera &camera);
  void OnUpdateMainCameraPreview(Time ts, const glm::vec2 &viewSize = {0, 0});
  void OnUpdateSimulation(Time time, EditorCamera &camera);
  void OnUpdateRuntime(Time ts, const glm::vec2 &viewSize = {0, 0});

  void ShutdownRuntime();

  void OnViewportResize(uint32_t width, uint32_t height);

  void DuplicateEntity(Entity entity);
  Entity PasteEntity(Entity entity);

  Entity FindEntityByName(const std::string_view &name);
  Entity GetEntityByUUID(UUID entityID);

  // The canvas space a UI entity (or a canvas itself) lives in. Null if it isn't laid out.
  const UICanvasSpace *GetCanvasSpace(UUID uiEntity) const;
  bool ComputeCanvasToWorld(UUID uiEntity, glm::mat4 &out) const;

  // World-space bounds of an entity (and its children): UI rects through their canvas, sprites,
  // circles and colliders by their quads, anything else by its position. False if empty.
  // The box around what `root` shows (its mesh, sprite, colliders, UI rect; its children's too),
  // measured in `space` (world by default; the inverse of root's world transform gives its own).
  bool ComputeEntityBounds(Entity root, bool includeChildren, glm::vec3 &outMin, glm::vec3 &outMax,
                           const glm::mat4 &space = glm::mat4(1.0f));
  // Draws the whole scene, UI included, through the given camera into whatever is bound.
  // Used for asset thumbnails; lays the UI out on its own virtual canvas first.
  void RenderPreview(const glm::mat4 &projection, const glm::mat4 &cameraTransform);
  void PreparePreview(); // transforms + UI layout only, e.g. before ComputeEntityBounds
  // A world-space ray onto a UI entity's canvas plane, in that canvas's units.
  bool RayToCanvas(UUID uiEntity, const glm::vec3 &origin, const glm::vec3 &dir, glm::vec2 &out) const;
  // Runtime pointer (game-view pixels, Y up) into a UI entity's canvas: unchanged for camera
  // canvases, unprojected through the game camera onto the plane for world-space ones.
  bool ViewToCanvas(UUID uiEntity, const glm::vec2 &viewPixel, glm::vec2 &out) const;
  float GetUIScale(const UUID &id) const;

  Entity FindEventSystem();       // first active EventSystemComponent, or empty
  Entity EnsureEventSystem();     // returns the existing one or creates it
  Entity FindOrCreateCanvas();    // the first canvas, or a new one

  // Kept so the viewport panel and script glue don't change.
  void SetUIInput(const UIInputFrame &f);
  bool IsPointerOverUI() const;
  UUID GetSelectedUI() const;
  void SetSelectedUI(Entity e);

  const std::vector<UIDrawItem> &GetUIDrawList() const { return m_UIDrawList; }

  // A descendant of `root` by names, e.g. "Fill Area/Fill". Names are what prefab sync matches
  // on, so these references survive copies and prefab instances, unlike UUIDs. Empty = none.
  Entity FindDescendantByPath(Entity root, std::string_view path);

  // Where a dropdown's option list goes when open (canvas pixels): below it, or above if it
  // would run off the bottom of the screen. False if the dropdown isn't laid out.
  bool GetDropdownListRect(UUID dropdown, UIScreenRect &out) const;
  // Index of the option under `p`, or -1.
  int GetDropdownItemAt(UUID dropdown, const glm::vec2 &p) const;
  // An Input Text's text: the character boundary nearest a point in its canvas (a byte offset
  // into its Text; -1 when it isn't laid out), and how far along its text a boundary is (canvas
  // pixels from the text's start).
  int GetInputTextIndexAt(UUID inputText, const glm::vec2 &p) const;
  float GetInputTextAdvance(UUID inputText, int index) const;

  Entity GetPrimaryCameraEntity();

  template <typename... Components> auto GetAllComponentsWith() {
    return m_Registry.view<Components...>();
  }

  entt::registry &GetReg() { return m_Registry; }

  bool IsRunning() { return m_IsRunning; }
  glm::uvec2 GetViewportSize() const { return {m_ViewportWidth, m_ViewportHeight}; }

  void ReparentEntity(Entity e, Entity newParent);
  void MoveEntityBefore(Entity e, Entity targetEntity);
  void MoveEntityAfter(Entity e, Entity targetEntity);

  void RegisterParents();
  // Every object's Active / HierarchyActive worked out again from its own toggle and its parents'
  // (a scene saved while a change didn't reach every child loads right).
  void RefreshActiveStates();

  void UpdateAllPrefabs();

  Entity FindOwningCanvas(Entity entity);
  bool IsUnderCanvas(Entity entity);
  // In a UI prefab being edited: under its root, a UI element that has no canvas of its own. It
  // lays out on a stand-in canvas that's never an entity, so it isn't saved or spawned with it.
  bool IsOnPrefabCanvas(Entity entity);

  // ---- Audio (while running): an entity's Audio Source ----
  void PlayAudio(Entity entity);
  void PauseAudio(Entity entity);
  void StopAudio(Entity entity);
  bool IsAudioPlaying(Entity entity);
  float GetAudioTime(Entity entity); // seconds into its clip

  // ---- Script drawing (Draw::Line...): this frame's lines, in the game view and render textures ----
  void AddScriptLine(const glm::vec3 &a, const glm::vec3 &b, const glm::vec4 &color);

  // ---- Animators (while running) ----
  AnimatorPlayback *GetAnimatorPlayback(Entity entity); // null when it has none
  // An avatar's pose solver while it's posed (null before its first tracking, or with no body).
  const AvatarRig *GetAvatarRig(UUID id) const {
    auto it = m_Avatars.find(id);
    return it != m_Avatars.end() ? &it->second : nullptr;
  }
  static constexpr uint64_t kPrefabCanvasID = 1; // that canvas, in UIDrawItem::Canvas

  std::vector<UUID> &GetRootEntities() { return m_RootEntities; }

  const UIScreenRect *GetUIRect(UUID entityID) const;
  Entity PickUI(const glm::vec3 &rayOrigin, const glm::vec3 &rayDir); // editor: topmost graphic hit, any canvas

  void SetPrefabScene(const bool &isPrefab) { m_IsPrefabScene = isPrefab; }
  bool IsPrefabScene() const { return m_IsPrefabScene; }

  void MarkDirty();

  static AssetType GetStaticType() { return AssetType::Scene; }
  virtual AssetType GetType() const override { return GetStaticType(); }

  float GetFixedTimeStep() const { return m_FixedTimeStep; } // seconds per physics step

public:
  struct UIElementInfo {
    bool Valid = false;
    glm::vec2 Min{0.0f}, Max{0.0f};     // viewport pixels, Y-up
    bool Hovered = false, Pressed = false, Selected = false;
    bool Interactable = false;          // CanvasGroup chain AND selectable flag
    float Alpha = 1.0f;                 // accumulated CanvasGroup alpha
  };

  UIElementInfo GetUIElementInfo(UUID id) const;

private:
  template <typename T> void OnComponentAdded(Entity entity, T &component);

private:
  void RecursiveCopyTo(Ref<Scene> &target, const UUID &entityID);

  void SyncEntityComponentsFromPrefab(Entity dstEntity, Entity srcPrefabEntity, bool preserveInstanceTransform, bool forceUpdate);
  void SyncPrefabHierarchyRecursive(Entity dstEntity, Entity srcPrefabEntity, AssetHandle prefabID, uint32_t prefabVersion, bool forceUpdate);
  void RecursiveUpdatePrefabs(const UUID &entityID, bool forceUpdate = false);

  void OnPhysicsStart();
  void OnPhysicsUpdate(Time ts);
  void OnPhysicsStop();

  void OnScriptStart();

  void UpdateTransforms();
  void CalculateTransformRecursive(Entity e, const glm::mat4 &parentWorldMatrix);

  void UpdateUILayout(const glm::vec2 &sizeOverride = {0, 0});
  void UpdateUINodeRecursive(Entity entity, const UIScreenRect &parentRect, float canvasScale,
                           const UIGroupState &parentGroup, UUID inheritedTint,
                           std::vector<UIDrawItem> &out, const UIScreenRect *clip = nullptr,
                           const UIScreenRect *cellRect = nullptr);
  // A Grid Layout's children: placed in cells, scrolled; returns their rects in `cells`.
  void LayoutGrid(Entity grid, const UIScreenRect &rect, float canvasScale, std::vector<std::pair<Entity, UIScreenRect>> &cells);
  void DrawScrollbars(const UIDrawItem &gridItem, UIDrawPass pass);
public:
  // A Grid Layout's scrollbar (axis 0 horizontal, 1 vertical), in canvas pixels: false if it isn't shown.
  bool GetScrollbarRects(UUID grid, int axis, UIScreenRect &track, UIScreenRect &thumb) const;
  // Whether `point` (canvas pixels) is inside the item's mask, if any.
  static bool InsideClip(const UIDrawItem &item, const glm::vec2 &point) {
    return !item.Clipped || item.Clip.Contains(point);
  }
private:

  void UpdateUITints(float dt);
  const UIDrawItem *FindUIDrawItem(UUID id) const;
  glm::vec4 UITintFor(const UIDrawItem &item) const;
  void DrawUIList(UIDrawPass pass);
  void DrawWorldCanvases(); // inside the game camera's world pass

  void DrawUICanvases(EditorCamera &camera);
  void DrawUICanvases();
public:
  // The scene into `target` through any camera (ExternalRendering: script render textures).
  // `layers`: the render layers drawn (0: the primary camera's).
  void RenderView(Framebuffer &target, const glm::mat4 &projection, const glm::mat4 &cameraTransform, uint32_t layers = 0);
private:


  void DrawUIQuad(const UIScreenRect &rect, const glm::vec4 &color, const SpriteFrame &frame, int entityID, const glm::mat4 &canvasToWorld);
  void DrawInputText(Entity e, const UIScreenRect &rect, const UIDrawItem &item, const glm::vec4 &tint, int id,
                     const glm::mat4 &toWorld);
  void DrawUIText(const UIScreenRect &rect, const TextComponent &text, float canvasScale,
                  const glm::vec4 &tint, int entityID, const glm::mat4 &canvasToWorld);
  void DrawOpenDropdown(UIDrawPass pass);
  const UIScreenRect *m_UIClip = nullptr; // the mask the item being drawn is cut to
  glm::vec2 CameraCanvasLayoutSize(Entity camera, const CanvasComponent &canvas) const;
  glm::mat4 CameraCanvasToWorld(Entity camera, const glm::vec2 &layoutSize, bool virtualCanvas) const;

  // Before layout: sliders position their fill/handle, dropdowns update their caption.
  void DriveUIControls();

  Entity CreateUIElement(const std::string &name, Entity parent);

  // Queues the entity in a vector to be deleted
  // after disabling any physics or scripts
  void DeleteRuntimeEntity(Entity e);

  // Deletes the entities in the queue after
  // having physics and scripts disabled
  void DeleteRuntimeEntities();

  // Deletes the edit time entity
  void DeleteEditTimeEntity(Entity e);

private:
  void ExecuteSceneCommandQueue();
private:
  entt::registry m_Registry;
  uint32_t m_ViewportWidth = 0, m_ViewportHeight = 0;


  float m_FixedTimeStep = 0.02f;


  // The render layers drawn now (a game camera's Culling Mask; everything in the editor's view).


  uint32_t m_RenderMask = 0xFFFFFFFFu;
  float m_Accumulator = 0.0f;

  std::vector<UUID> m_DeletedEntities;
  std::unordered_map<UUID, entt::entity> m_EntityMap;
  std::vector<UUID> m_RootEntities;

  std::unordered_map<UUID, UIScreenRect> m_UIRects;
  std::vector<UUID> m_UICanvasOrder;

  std::vector<UIDrawItem> m_UIDrawList;                 // back-to-front
  std::unordered_map<UUID, uint32_t> m_UIDrawIndex;     // UUID -> index into m_UIDrawList
  std::unordered_map<UUID, glm::vec4> m_UITints;        // current faded tint per selectable

  bool m_UIVirtualCanvas = false;            // editor only: lay out without a game camera
  glm::vec2 m_UILayoutSize{1920.0f, 1080.0f}; // size used by the most recent layout pass
  static constexpr float kVirtualPixelsPerUnit = 200.0f; // 1920x1080 -> 9.6 x 5.4 world units
  glm::vec2 m_UIViewOrigin{0.0f};
  std::unordered_map<UUID, UICanvasSpace> m_CanvasSpaces;
  UUID m_LayoutCanvas = 0;            // canvas being laid out (tags draw items)
  glm::mat4 m_GameViewProjection{1.0f}; // the game camera, for world-space canvas input
  glm::vec2 m_GameViewSize{1.0f};

  bool m_EventSystemActive = false;

  bool m_IsDirty = false;

  bool m_IsRunning = false;
  bool m_IsPaused = false;

  bool m_IsPrefabScene = false;

  // Audio Sources' sounds while running.
  struct AudioSourceState {
    uint32_t Sound = 0;
    AssetHandle Clip = 0;
    bool Spatial = false;
    bool PausedByScene = false; // (the game paused, or the object hidden)
  };
  std::unordered_map<UUID, AudioSourceState> m_AudioSources;
  std::unordered_set<UUID> m_AudioStarted; // Play On Start done
  bool m_AudioPaused = false;
  std::unordered_map<UUID, AnimatorPlayback> m_Animators;
  std::unordered_map<UUID, AvatarRig> m_Avatars; // (built when first posed)
  std::unordered_set<UUID> m_AvatarsWarned;
  struct ScriptLine {
    glm::vec3 A, B;
    glm::vec4 Color;
  };
  std::vector<ScriptLine> m_ScriptLines;
  void DrawScriptLines();
  void UpdateAnimators(float dt);
  void UpdateAvatars(float dt); // (full-body avatars posed from their tracking)
  void UpdateAudio();
  void StopAllAudio();
  AudioSourceState *EnsureAudioSound(Entity entity);

  std::vector<std::function<void()>> m_SceneCommandQueue;
  std::mutex m_SceneCommandQueueMutex;

  friend class Entity;
  friend class EventSystem;
  friend class Physics;
  friend class PrefabManager;
  friend class InspectorPanel;
};
} // namespace CatEngine
