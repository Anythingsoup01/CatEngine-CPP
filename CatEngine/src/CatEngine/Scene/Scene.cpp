#include "cepch.h" // IWYU pragma: keep
#include "Scene.h"
#include "CatEngine/XR/XR.h"
#include "CatEngine/Audio/AudioClip.h"
#include "CatEngine/Audio/AudioEngine.h"
#include "CatEngine/Renderer/ExternalRendering.h"
#include "CatEngine/Renderer/Framebuffer.h"
#include "CatEngine/Animation/AnimatorController.h"

#include "Components/Components.h" // IWYU pragma: keep

#include "Entity.h"

#include "CatEngine/AssetManager/AssetManager.h"
#include "CatEngine/AssetManager/Assets/Fonts/Fonts.h"
#include "CatEngine/AssetManager/Assets/Fonts/TextLayout.h"
#include "CatEngine/Editor/PanelManager.h"
#include "CatEngine/Editor/Panels/ConsolePanel.h"
#include "CatEngine/Network/Network.h"
#include "CatEngine/Physics/Physics.h"
#include "CatEngine/Prefab/Prefab.h"
#include "CatEngine/Prefab/PrefabManager.h"
#include "CatEngine/Project/Project.h"
#include "CatEngine/Renderer/Renderer2D.h"
#include "CatEngine/Renderer/Renderer3D.h"
#include "CatEngine/Renderer/RenderCommand.h"
#include "CatEngine/Scripting/ScriptEngine.h"
#include "UI/UIEventInvoker.h"

namespace CatEngine {

namespace SceneUtil {

static UIScreenRect ComputeNodeRect(const RectTransformComponent &rt, const UIScreenRect &parent, float scale) {
  CE_PROFILE_FUNCTION();
  const glm::vec2 parentSize = parent.Max - parent.Min;

  const glm::vec2 anchorMinPx = parent.Min + rt.AnchorMin * parentSize;
  const glm::vec2 anchorMaxPx = parent.Min + rt.AnchorMax * parentSize;
  const glm::vec2 anchorSize = anchorMaxPx - anchorMinPx;

  const glm::vec2 size = anchorSize + rt.Size * scale;

  // The pivot sits at the same normalized point between the anchors, plus the offset.
  const glm::vec2 pivotPos =
      anchorMinPx + anchorSize * rt.Pivot + rt.Position * scale;

  const glm::vec2 minCorner = pivotPos - size * rt.Pivot;
  return UIScreenRect{minCorner, minCorner + size};
}

static UIGroupState ResolveGroup(Entity e, const UIGroupState &parent) {
  CE_PROFILE_FUNCTION();
  if (!e.HasComponent<CanvasGroupComponent>())
    return parent;
  const auto &g = e.GetComponent<CanvasGroupComponent>();
  UIGroupState out;
  if (g.IgnoreParentGroups) {
    out = {g.Alpha, g.Interactable, g.BlocksRaycasts};
  } else {
    out.Alpha = parent.Alpha * g.Alpha;
    out.Interactable = parent.Interactable && g.Interactable;
    out.BlocksRaycasts = parent.BlocksRaycasts && g.BlocksRaycasts;
  }
  out.Alpha = std::clamp(out.Alpha, 0.0f, 1.0f);
  return out;
}

template <typename... Component>
static void CopyComponentIfExists(Entity dst, Entity src, bool forced) {
  CE_PROFILE_FUNCTION();
  (
    [&]() {
      if (src.HasComponent<Component>()) {
        auto &component = dst.AddOrReplaceComponent<Component>(src.GetComponent<Component>());
        if (forced)
          component.PrefabDirty = false;
      }
    }(),
    ...);
}

template <typename... Component>
static void CopyComponentIfExists(ComponentGroup<Component...>, Entity dst,
                                  Entity src, bool forced = false) {
  CE_PROFILE_FUNCTION();
  CopyComponentIfExists<Component...>(dst, src, forced);
}

// Copies each component the prefab has, unless the instance overrode it (PrefabDirty).
// An instance that doesn't have the component yet (it was just added to the prefab) always
// gets it: reading PrefabDirty from a component the instance lacks is what crashed here.
template <typename... Component>
static void CopyComponentIfExistsAndNotDirty(Entity dst, Entity src) {
  CE_PROFILE_FUNCTION();
  (
    [&]() {
      if (!src.HasComponent<Component>())
        return;
      if (!dst.HasComponent<Component>() || !dst.GetComponent<Component>().PrefabDirty)
        dst.AddOrReplaceComponent<Component>(src.GetComponent<Component>());
    }(),
    ...);
}

template <typename... Component>
static void CopyComponentIfExistsAndNotDirty(ComponentGroup<Component...>, Entity dst,
                                             Entity src) {
  CE_PROFILE_FUNCTION();
  CopyComponentIfExistsAndNotDirty<Component...>(dst, src);
}

} // namespace SceneUtil

using namespace SceneUtil;

Scene::Scene() { CE_PROFILE_FUNCTION(); }

Scene::~Scene() { CE_PROFILE_FUNCTION(); ShutdownRuntime(); }

void Scene::RecursiveCopyTo(Ref<Scene> &target, const UUID &entityID) {
  CE_PROFILE_FUNCTION();
  if (!target)
    return;

  Entity srcEntityWrapper = GetEntityByUUID(entityID);
  UUID uuid = srcEntityWrapper.GetUUID();
  std::string name = srcEntityWrapper.GetName();
  UUID parent = srcEntityWrapper.GetComponent<RelationshipComponent>().Parent;
  Entity destEntityWrapper = target->CreateEntityWithUUID(uuid, name, parent);

  if (!destEntityWrapper)
    return;

  CopyComponentIfExists<
    TagComponent,
    LayerComponent,
    ObjectStateComponent,
    TransformComponent,
    CameraComponent,
    SpriteRendererComponent,
    CircleRendererComponent,
    MeshRendererComponent,
    DirectionalLightComponent,
    PointLightComponent, SpotLightComponent,
    Rigidbody2DComponent,
    BoxCollider2DComponent,
    CircleCollider2DComponent,
    Rigidbody3DComponent,
    BoxCollider3DComponent,
    SphereCollider3DComponent,
    CapsuleCollider3DComponent,
    MeshCollider3DComponent,
    ScriptComponentContainer,
    PrefabLinkComponent,
    RectTransformComponent,
    ButtonVisualComponent,
    PanelComponent,
    TextComponent,
    SliderComponent,
    DropdownComponent,
    InputTextComponent,
    CanvasComponent,
    CanvasGroupComponent, GridLayoutComponent, AudioSourceComponent, AudioListenerComponent, AnimatorComponent, NetworkObjectComponent, AvatarComponent, XRRigComponent, XRGrabbableComponent, XRGrabAnchorComponent, XRLocomotionComponent, XRUIPointerComponent, XRHandModelComponent, XRAvatarComponent,
    SelectableComponent,
    EventSystemComponent
    >(destEntityWrapper, srcEntityWrapper, false);

  auto &rc = srcEntityWrapper.GetComponent<RelationshipComponent>();
  for (auto &child : rc.Children) {
    RecursiveCopyTo(target, child);
  }
}

void Scene::CopyTo(Ref<Scene> &target) {
  CE_PROFILE_FUNCTION();

  target->m_ViewportWidth = m_ViewportWidth;
  target->m_ViewportHeight = m_ViewportHeight;
  target->m_Handle = m_Handle;

  for (auto &parent : m_RootEntities) {
    RecursiveCopyTo(target, parent);
  }

  target->RegisterParents();
  target->UpdateAllPrefabs();
  auto assetManager = Project::GetActive()->GetEditorAssetManager();
  assetManager->GetAsset(m_Handle)->SetDirty(false);
}

void Scene::OnUpdateEditor(Time ts, EditorCamera &camera) {
  CE_PROFILE_FUNCTION();

  if (!m_IsRunning) {
    ExecuteSceneCommandQueue();
    Entity cam = GetPrimaryCameraEntity();
    m_UIVirtualCanvas = !cam || cam.GetComponent<CameraComponent>().Camera.GetProjectionType()
      != SceneCamera::ProjectionType::Orthographic;
    glm::vec2 layoutSize{0.0f};
    if (cam && !m_UIVirtualCanvas) {
      auto &cc = cam.GetComponent<CameraComponent>();
      cc.ApplyView(cc.Resolve(m_ViewportWidth, m_ViewportHeight));

      // Stable design size, independent of the editor panel.
      glm::vec2 ref{1920.0f, 1080.0f};
      for (auto id : m_Registry.view<CanvasComponent>()) {
        ref = m_Registry.get<CanvasComponent>(id).ReferenceResolution;
        break;
      }
      ref = glm::max(ref, glm::vec2(1.0f));

      switch (cc.AspectMode) {
        case CameraAspectMode::Pixels:
          layoutSize = glm::max(cc.Resolution, glm::vec2(1.0f));
          break;
        case CameraAspectMode::Ratio:
          layoutSize = {ref.y * cc.AspectRatio.x / std::max(cc.AspectRatio.y, 0.001f), ref.y};
          break;
        default:
          layoutSize = ref;
          break;
      }
    }
    UpdateUILayout(layoutSize);
    UpdateUITints(1.0f);
  }

  UpdateTransforms();

  Render3D(camera.GetViewProjection(), camera.GetPosition());
  Renderer2D::BeginScene(camera);
  const auto &rootEntities = GetRootEntities();
  for (auto entityID : rootEntities) {
    Entity rootEntity = GetEntityByUUID(entityID);
    if (rootEntity) {
      // Pass identity matrix (1.0) as the base parent matrix for roots
      DrawEntityRecursive(rootEntity, glm::mat4(1.0f));
    }
  }
  Renderer2D::EndScene();

  if (!m_IsRunning)
    DrawUICanvases(camera);
}

void Scene::OnUpdateMainCameraPreview(Time ts, const glm::vec2 &viewSize) {
  CE_PROFILE_FUNCTION();

  glm::vec2 viewSizeT = viewSize;
  if (viewSize.x <= 0.0f || viewSize.y <= 0.0f)
    viewSizeT = {(float)m_ViewportWidth, (float)m_ViewportHeight};

  UpdateTransforms();

  CameraComponent *mainCamera = nullptr;
  glm::mat4 cameraTransform{1.0f};
  CameraViewInfo view;
  m_UIViewOrigin = {0.0f, 0.0f};
  {
    auto cameras = m_Registry.view<CameraComponent>();
    for (auto entity : cameras) {
      auto &cc = cameras.get<CameraComponent>(entity);
      if (cc.Primary && cc.Active) {
        Entity e{entity, this};
        mainCamera = &cc;
        cameraTransform = e.GetWorldTransform();
        view = cc.Resolve((uint32_t)viewSizeT.x, (uint32_t)viewSizeT.y);
        cc.ApplyView(view);
        m_UIViewOrigin = glm::vec2(view.Origin);
        break;
      }
    }
  }

  // The UI lays out against the camera's (possibly letterboxed) output, not the whole panel.
  m_UIVirtualCanvas = false;
  UpdateUILayout(mainCamera ? glm::vec2(view.Size) : viewSizeT);

  if (mainCamera) {
    if (mainCamera->ClearMode == CameraClearMode::SolidColor)
      RenderCommand::ClearRegion(view.Origin.x, view.Origin.y, view.Size.x, view.Size.y,
                                 mainCamera->BackgroundColor);
    RenderCommand::SetViewport(view.Origin.x, view.Origin.y, view.Size.x, view.Size.y);

    m_GameViewProjection = mainCamera->Camera.GetProjection() * glm::inverse(cameraTransform);
    m_GameViewSize = glm::vec2(view.Size);
    m_RenderMask = mainCamera->CullingMask; // (only the render layers it draws)
    Render3D(m_GameViewProjection, glm::vec3(cameraTransform[3]));
    Renderer2D::BeginScene(mainCamera->Camera.GetProjection(), cameraTransform);
    const auto &rootEntities = GetRootEntities();
    for (auto entityID : rootEntities) {
      Entity rootEntity = GetEntityByUUID(entityID);
      if (rootEntity)
        DrawEntityRecursive(rootEntity, glm::mat4(1.0f));
    }
    DrawWorldCanvases(); // world-space UI is part of what this camera sees
    DrawScriptLines();
    Renderer2D::EndScene();
    m_RenderMask = 0xFFFFFFFFu;
  }

  DrawUICanvases(); // ortho over m_UILayoutSize, so it fills the current viewport

  RenderCommand::SetViewport(0, 0, (uint32_t)viewSizeT.x, (uint32_t)viewSizeT.y);
}

void Scene::OnPauseStart() { CE_PROFILE_FUNCTION(); m_IsPaused = true; }

void Scene::OnPauseStop() { CE_PROFILE_FUNCTION(); m_IsPaused = false; }

void Scene::OnRuntimeStart() {
  CE_PROFILE_FUNCTION();
  m_IsRunning = true;
  m_AudioSources.clear();
  m_AudioStarted.clear();
  m_AudioPaused = false;
  m_Animators.clear();
  Network::OnSceneStart(*this); // (before scripts: their OnStart may start a server)
  OnPhysicsStart();
  OnScriptStart();
}

void Scene::OnUpdateRuntime(Time time, const glm::vec2 &viewSize) {
  CE_PROFILE_FUNCTION();
  ExecuteSceneCommandQueue();
  m_ScriptLines.clear(); // (last frame's: drawn there, and into its render textures)
  Network::BeginFrame(*this); // (what arrived: spawns, owners, scripts' messages)
  // The headset's frame: the rig's head and hands where they are now, for everything after.
  XR::Update(*this, time.deltaTime());
  if (XR::GetRig())
    UpdateTransforms();

  float frameTime = time.deltaTime();

  if (frameTime > 0.25f)
    frameTime = 0.25f;

  if (!m_IsPaused) {
    m_Accumulator += frameTime;

    while (m_Accumulator >= m_FixedTimeStep) {
      // Loads the delete command to run the next update frame, allowing the physics engine to catch up
      DeleteRuntimeEntities();

      // Update Scripts
      ScriptEngine::GetMutable().OnFixedUpdate(Time(m_FixedTimeStep));
      // Physics (2D and 3D)
      OnPhysicsUpdate(Time(m_FixedTimeStep));

      m_Accumulator -= m_FixedTimeStep;
    }

    ScriptEngine::GetMutable().OnUpdate(time.deltaTime());
    XR::UpdateComponents(*this, frameTime); // (grabbing, moving, pointing: after scripts, before it's sent)
    UpdateAnimators(frameTime);
  }

  Network::EndFrame(*this); // (remote objects placed; this tick's transforms sent)
  if (!m_IsPaused)
    UpdateAvatars(frameTime);
  UpdateTransforms();
  XR::Render(*this); // (the eyes, from where everything ended up)
  UpdateAudio();

  glm::vec2 viewSizeT = viewSize;
  if (viewSize.x <= 0.0f || viewSize.y <= 0.0f)
    viewSizeT = {(float)m_ViewportWidth, (float)m_ViewportHeight};

  // Input runs only while an active EventSystemComponent exists. It hit-tests against
  // last frame's layout, so it runs before the layout is rebuilt.
  if (Entity es = FindEventSystem()) {
    EventSystem::Get().SetContext(this);
    EventSystem::Get().Update(time.deltaTime(), m_UIViewOrigin, m_UILayoutSize, es.GetComponent<EventSystemComponent>());
    m_EventSystemActive = true;
  } else if (m_EventSystemActive) {
    EventSystem::Get().Reset(); // removed or disabled mid-play: release everything
    m_EventSystemActive = false;
  }

  CameraComponent *mainCamera = nullptr;
  glm::mat4 cameraTransform{1.0f};
  CameraViewInfo view;
  m_UIViewOrigin = {0.0f, 0.0f};
  {
    auto cameras = m_Registry.view<CameraComponent>();
    for (auto entity : cameras) {
      auto &cc = cameras.get<CameraComponent>(entity);
      if (cc.Primary && cc.Active) {
        Entity e{entity, this};
        mainCamera = &cc;
        cameraTransform = e.GetWorldTransform();
        view = cc.Resolve((uint32_t)viewSizeT.x, (uint32_t)viewSizeT.y);
        cc.ApplyView(view);
        m_UIViewOrigin = glm::vec2(view.Origin);
        break;
      }
    }
  }

  m_UIVirtualCanvas = false;
  UpdateUILayout(mainCamera ? glm::vec2(view.Size) : viewSizeT);
  UpdateUITints(time.deltaTime());

  if (mainCamera) {
    if (mainCamera->ClearMode == CameraClearMode::SolidColor)
      RenderCommand::ClearRegion(view.Origin.x, view.Origin.y, view.Size.x, view.Size.y,
                                 mainCamera->BackgroundColor);
    RenderCommand::SetViewport(view.Origin.x, view.Origin.y, view.Size.x, view.Size.y);

    m_GameViewProjection = mainCamera->Camera.GetProjection() * glm::inverse(cameraTransform);
    m_GameViewSize = glm::vec2(view.Size);
    m_RenderMask = mainCamera->CullingMask; // (only the render layers it draws)
    Render3D(m_GameViewProjection, glm::vec3(cameraTransform[3]));
    Renderer2D::BeginScene(mainCamera->Camera.GetProjection(), cameraTransform);
    const auto &rootEntities = GetRootEntities();
    for (auto entityID : rootEntities) {
      Entity rootEntity = GetEntityByUUID(entityID);
      if (rootEntity)
        DrawEntityRecursive(rootEntity, glm::mat4(1.0f));
    }
    DrawWorldCanvases(); // world-space UI is part of what this camera sees
    Renderer2D::EndScene();
    m_RenderMask = 0xFFFFFFFFu;
  }

  DrawUICanvases();

  RenderCommand::SetViewport(0, 0, (uint32_t)viewSizeT.x, (uint32_t)viewSizeT.y);
}

// ---------------------------------------------------------------------------
// Audio
// ---------------------------------------------------------------------------

static bool EntityActive(Entity e) {
  return !e.HasComponent<ObjectStateComponent>() || e.GetComponent<ObjectStateComponent>().Active;
}

Scene::AudioSourceState *Scene::EnsureAudioSound(Entity e) {
  if (!e || !e.HasComponent<AudioSourceComponent>())
    return nullptr;
  const auto &src = e.GetComponent<AudioSourceComponent>();
  AudioSourceState &state = m_AudioSources[e.GetUUID()];
  if (state.Sound != 0 && state.Clip == src.Clip && state.Spatial == src.Spatial)
    return &state;
  if (state.Sound != 0) // (the clip changed: a new sound)
    AudioEngine::DestroySound(state.Sound);
  state = {};
  state.Clip = src.Clip;
  state.Spatial = src.Spatial;
  if (src.Clip == 0 || !AssetManager::IsAssetHandleValid(src.Clip) || AssetManager::GetAssetType(src.Clip) != AssetType::AudioClip)
    return &state;
  if (Ref<AudioClip> clip = AssetManager::GetAsset<AudioClip>(src.Clip))
    state.Sound = AudioEngine::CreateSound(clip->GetPath(), src.Bus, src.Spatial);
  return &state;
}

void Scene::UpdateAudio() {
  CE_PROFILE_FUNCTION();
  // Where the game hears from: the first active listener, or the primary camera.
  Entity listener;
  for (auto id : m_Registry.view<AudioListenerComponent>()) {
    Entity e{id, this};
    if (e.GetComponent<AudioListenerComponent>().Active && EntityActive(e)) {
      listener = e;
      break;
    }
  }
  if (!listener)
    listener = GetPrimaryCameraEntity();
  if (listener) {
    const glm::mat4 w = listener.GetWorldTransform();
    AudioEngine::SetListener(glm::vec3(w[3]), -glm::normalize(glm::vec3(w[2])), glm::normalize(glm::vec3(w[1])));
  }

  const bool paused = m_IsPaused;
  for (auto id : m_Registry.view<AudioSourceComponent>()) {
    Entity e{id, this};
    const UUID uuid = e.GetUUID();
    const auto &src = e.GetComponent<AudioSourceComponent>();
    const bool active = EntityActive(e);
    // Play On Start: the first frame it's active.
    if (active && m_AudioStarted.insert(uuid).second && src.PlayOnStart)
      if (AudioSourceState *state = EnsureAudioSound(e))
        AudioEngine::Play(state->Sound);
    auto it = m_AudioSources.find(uuid);
    if (it == m_AudioSources.end())
      continue;
    AudioSourceState *state = EnsureAudioSound(e); // (a changed clip)
    const uint32_t sound = state->Sound;
    AudioEngine::SetVolume(sound, src.Volume);
    AudioEngine::SetPitch(sound, src.Pitch);
    AudioEngine::SetLooping(sound, src.Loop);
    AudioEngine::SetBus(sound, src.Bus);
    if (src.Spatial) {
      AudioEngine::SetPosition(sound, glm::vec3(e.GetWorldTransform()[3]));
      AudioEngine::SetRange(sound, src.MinDistance, src.MaxDistance);
    }
    // The game paused or the object hidden: paused with it, and back after.
    const bool hold = paused || !active;
    if (hold && !state->PausedByScene && AudioEngine::IsPlaying(sound)) {
      AudioEngine::Pause(sound);
      state->PausedByScene = true;
    } else if (!hold && state->PausedByScene) {
      AudioEngine::Play(sound);
      state->PausedByScene = false;
    }
  }
  // Sounds of objects that are gone (or lost their source).
  for (auto it = m_AudioSources.begin(); it != m_AudioSources.end();) {
    Entity e = GetEntityByUUID(it->first);
    if (e && e.HasComponent<AudioSourceComponent>()) {
      ++it;
      continue;
    }
    AudioEngine::DestroySound(it->second.Sound);
    it = m_AudioSources.erase(it);
  }
  m_AudioPaused = paused;
}

void Scene::UpdateAnimators(float dt) {
  CE_PROFILE_FUNCTION();
  for (auto id : m_Registry.view<AnimatorComponent>()) {
    Entity e{id, this};
    if (!EntityActive(e))
      continue;
    const auto &animator = e.GetComponent<AnimatorComponent>();
    const AssetHandle h = animator.Controller;
    if (h == 0 || !AssetManager::IsAssetHandleValid(h) || AssetManager::GetAssetType(h) != AssetType::AnimatorController)
      continue;
    Ref<AnimatorController> controller = AssetManager::GetAsset<AnimatorController>(h);
    if (!controller)
      continue;
    auto [it, fresh] = m_Animators.try_emplace(e.GetUUID());
    if (fresh || it->second.State < 0)
      it->second.Reset(*controller);
    it->second.Advance(*controller, dt * animator.Speed);
    it->second.Apply(*controller, e);
  }
  std::erase_if(m_Animators, [&](const auto &entry) { return !GetEntityByUUID(entry.first); });
}

void Scene::UpdateAvatars(float dt) {
  CE_PROFILE_FUNCTION();
  for (auto id : m_Registry.view<AvatarComponent>()) {
    Entity e{id, this};
    if (!EntityActive(e))
      continue;
    auto &avatar = e.GetComponent<AvatarComponent>();
    if (!avatar.Tracked)
      continue;
    auto [it, fresh] = m_Avatars.try_emplace(e.GetUUID());
    if (fresh || !it->second.StillValid(*this)) {
      if (!it->second.Build(e, avatar)) {
        if (m_AvatarsWarned.insert(e.GetUUID()).second)
          CE_CLI_WARN("Avatar '{}': no {}, {} and {} among its children: it's left as it is", e.GetName(),
                      avatar.BoneName(AvatarBone::Hips), avatar.BoneName(AvatarBone::Chest), avatar.BoneName(AvatarBone::Head));
        m_Avatars.erase(it);
        continue;
      }
    }
    it->second.Solve(e, avatar, dt);
  }
  std::erase_if(m_Avatars, [&](const auto &entry) { return !GetEntityByUUID(entry.first); });
}

AnimatorPlayback *Scene::GetAnimatorPlayback(Entity e) {
  if (!e)
    return nullptr;
  auto it = m_Animators.find(e.GetUUID());
  if (it != m_Animators.end())
    return &it->second;
  // (a script setting a parameter before the first update: playback starts with it)
  if (!m_IsRunning || !e.HasComponent<AnimatorComponent>())
    return nullptr;
  return &m_Animators[e.GetUUID()];
}

void Scene::StopAllAudio() {
  ExternalRendering::ReleaseAll(); // (scripts' render textures: their scripts are gone)
  AssetManager::ClearRuntimeAssets(); // (and their dynamic textures)
  for (auto &[id, state] : m_AudioSources)
    AudioEngine::DestroySound(state.Sound);
  m_AudioSources.clear();
  m_AudioStarted.clear();
  AudioEngine::ResetBusOverrides();
}

void Scene::PlayAudio(Entity e) {
  if (!m_IsRunning)
    return;
  if (AudioSourceState *state = EnsureAudioSound(e)) {
    state->PausedByScene = false;
    AudioEngine::Play(state->Sound);
  }
  if (e)
    m_AudioStarted.insert(e.GetUUID());
}

void Scene::PauseAudio(Entity e) {
  if (auto it = e ? m_AudioSources.find(e.GetUUID()) : m_AudioSources.end(); it != m_AudioSources.end())
    AudioEngine::Pause(it->second.Sound);
}

void Scene::StopAudio(Entity e) {
  if (auto it = e ? m_AudioSources.find(e.GetUUID()) : m_AudioSources.end(); it != m_AudioSources.end()) {
    AudioEngine::Stop(it->second.Sound);
    it->second.PausedByScene = false;
  }
}

float Scene::GetAudioTime(Entity e) {
  auto it = e ? m_AudioSources.find(e.GetUUID()) : m_AudioSources.end();
  return it != m_AudioSources.end() ? AudioEngine::GetCursor(it->second.Sound) : 0.0f;
}

bool Scene::IsAudioPlaying(Entity e) {
  auto it = e ? m_AudioSources.find(e.GetUUID()) : m_AudioSources.end();
  return it != m_AudioSources.end() && AudioEngine::IsPlaying(it->second.Sound);
}

void Scene::OnViewportResize(uint32_t width, uint32_t height) {
  CE_PROFILE_FUNCTION();
  if (m_ViewportWidth == width && m_ViewportHeight == height)
    return;

  m_ViewportWidth = width;
  m_ViewportHeight = height;

  auto view = m_Registry.view<CameraComponent>();
  for (auto entity : view) {
    auto &cc = view.get<CameraComponent>(entity);
    cc.ApplyView(cc.Resolve(width, height));
  }
}

void Scene::ShutdownRuntime() {
  CE_PROFILE_FUNCTION();
  if (!m_IsRunning) {
    return;
  }
  m_IsRunning = false;
  Network::OnSceneStop(*this);
  ScriptEngine::GetMutable().OnRuntimeStop();
  StopAllAudio();

  Physics::Get().Stop();

  if (m_EventSystemActive)
    EventSystem::Get().Reset();
  if (EventSystem::Get().GetContext() == this)
    EventSystem::Get().SetContext(nullptr); // (this scene is going: nothing may reach it through it)

  m_EventSystemActive = false;
  m_UITints.clear();
  m_UIDrawList.clear();
  m_UIDrawIndex.clear();
  m_UIRects.clear();

  // Clear any maps that reference entities
  m_EntityMap.clear();

  // Finally clear the registry
  m_Registry.clear();
}

void Scene::OnRuntimeStop() {
  CE_PROFILE_FUNCTION();
  m_IsRunning = false;
  Network::OnSceneStop(*this);
  XR::OnSceneStop(*this);
  OnPhysicsStop();
  ScriptEngine::GetMutable().OnRuntimeStop();
  StopAllAudio();

  if (m_EventSystemActive)
    EventSystem::Get().Reset();
  if (EventSystem::Get().GetContext() == this)
    EventSystem::Get().SetContext(nullptr); // (this scene is going: nothing may reach it through it)

  m_EventSystemActive = false;
  m_UITints.clear();
  m_UIDrawList.clear();
  m_UIDrawIndex.clear();
  m_UIRects.clear();

  auto view = m_Registry.view<ScriptComponentContainer>();
  for (auto entityID : view) {
    auto &container = view.get<ScriptComponentContainer>(entityID);
    for (auto &sc : container.Scripts) {
      sc.Loaded = false;
    }
  }
}

void Scene::OnSimulationStart() { CE_PROFILE_FUNCTION(); OnPhysicsStart(); }

void Scene::OnUpdateSimulation(Time time, EditorCamera &camera) {
  CE_PROFILE_FUNCTION();
  ExecuteSceneCommandQueue();
  UpdateTransforms();
  if (!m_IsPaused) {
    // Physics (2D and 3D), at the fixed step
    m_Accumulator += std::min(time.deltaTime(), 0.25f);
    while (m_Accumulator >= m_FixedTimeStep) {
      Physics::Get().Update(Time(m_FixedTimeStep));
      m_Accumulator -= m_FixedTimeStep;
    }
  }
  Render3D(camera.GetViewProjection(), camera.GetPosition());
  Renderer2D::BeginScene(camera);
  const auto &rootEntities = GetRootEntities();
  for (auto entityID : rootEntities) {
    Entity rootEntity = GetEntityByUUID(entityID);
    if (rootEntity) {
      // Pass identity matrix (1.0) as the base parent matrix for roots
      DrawEntityRecursive(rootEntity, glm::mat4(1.0f));
    }
  }
  Renderer2D::EndScene();
  // Only the editor camera's view: the main camera is drawn into its own panel by
  // OnUpdateMainCameraPreview. (A second pass here drew it over the scene view too.)
}

void Scene::OnSimulationStop() { CE_PROFILE_FUNCTION(); OnPhysicsStop(); }

void Scene::OnPhysicsStart() {
  CE_PROFILE_FUNCTION();

  UpdateTransforms();
  m_FixedTimeStep = std::clamp(Project::GetConfig().Physics.FixedTimeStep, 1.0f / 1000.0f, 0.25f);

  Physics::Get().Start(this);
}

void Scene::OnPhysicsUpdate(Time ts) { CE_PROFILE_FUNCTION(); Physics::Get().Update(ts); }

void Scene::OnPhysicsStop() { CE_PROFILE_FUNCTION(); Physics::Get().Stop(); }

void Scene::OnScriptStart() { CE_PROFILE_FUNCTION(); ScriptEngine::GetMutable().LoadRuntimeScripts(); }

void Scene::UpdateTransforms() {
  CE_PROFILE_FUNCTION();
  for (auto entityID : m_RootEntities) {
    Entity rootEntity = GetEntityByUUID(entityID);
    // Pass an identity matrix as the "parent" matrix for roots
    CalculateTransformRecursive(rootEntity, glm::mat4(1.0f));
  }
}

void Scene::CalculateTransformRecursive(Entity entity,
                                        const glm::mat4 &parentWorldMatrix) {
  CE_PROFILE_FUNCTION();
  auto &tc = entity.GetComponent<TransformComponent>();
  auto &rc = entity.GetComponent<RelationshipComponent>();

  // 1. Calculate true world matrix via matrix multiplication
  glm::mat4 worldMatrix = parentWorldMatrix * tc.GetLocalTransform();

  // 2. Decompose back into World fields for rendering and physics
  Math::DecomposeTransform(worldMatrix, tc.WorldPosition, tc.WorldRotation,
                           tc.WorldScale);

  // 3. Pass this world matrix down to all children
  for (auto childUUID : rc.Children) {
    Entity childEntity = GetEntityByUUID(childUUID);
    if (childEntity) {
      CalculateTransformRecursive(childEntity, worldMatrix);
    }
  }
}

// ---------------------------------------------------------------------------
// UI layout
// ---------------------------------------------------------------------------

Entity Scene::FindDescendantByPath(Entity root, std::string_view path) {
  CE_PROFILE_FUNCTION();
  if (!root || path.empty())
    return {};
  Entity cur = root;
  size_t start = 0;
  while (cur && start <= path.size()) {
    const size_t slash = path.find('/', start);
    const std::string_view name = path.substr(start, slash == std::string_view::npos ? std::string_view::npos : slash - start);
    Entity next;
    for (UUID id : cur.GetComponent<RelationshipComponent>().Children) {
      Entity child = GetEntityByUUID(id);
      if (child && child.GetName() == name) {
        next = child;
        break;
      }
    }
    cur = next;
    if (slash == std::string_view::npos)
      break;
    start = slash + 1;
  }
  return cur;
}

void Scene::DriveUIControls() {
  CE_PROFILE_FUNCTION();
  // Only writes when something changes, so this costs nothing for a slider at rest.
  auto setAnchors = [](RectTransformComponent &rt, glm::vec2 aMin, glm::vec2 aMax, bool horizontal,
                       bool stretchDriven) {
    const int a = horizontal ? 0 : 1; // driven axis
    const int c = 1 - a;              // cross axis
    RectTransformComponent want = rt;
    want.AnchorMin[a] = aMin[a];
    want.AnchorMax[a] = aMax[a];
    want.AnchorMin[c] = 0.0f;
    want.AnchorMax[c] = 1.0f;
    want.Position[a] = 0.0f;
    if (stretchDriven)
      want.Size[a] = 0.0f; // the fill spans exactly start..value; a handle keeps its own size
    if (want.AnchorMin != rt.AnchorMin || want.AnchorMax != rt.AnchorMax ||
        want.Position != rt.Position || want.Size != rt.Size) {
      want.AnchorPreset = UIAnchorPreset::Custom;
      rt = want;
    }
  };

  for (auto id : m_Registry.view<SliderComponent>()) {
    Entity e{id, this};
    auto &slider = e.GetComponent<SliderComponent>();
    slider.Value = slider.Sanitize(slider.Value);

    const bool h = slider.IsHorizontal();
    const float n = slider.Normalized();
    const float start = slider.IsReversed() ? 1.0f - n : 0.0f;
    const float end = slider.IsReversed() ? 1.0f : n;
    const float at = slider.IsReversed() ? 1.0f - n : n;

    if (Entity fill = FindDescendantByPath(e, slider.FillPath); fill && fill.HasComponent<RectTransformComponent>())
      setAnchors(fill.GetComponent<RectTransformComponent>(), {start, start}, {end, end}, h, true);
    if (Entity handle = FindDescendantByPath(e, slider.HandlePath); handle && handle.HasComponent<RectTransformComponent>())
      setAnchors(handle.GetComponent<RectTransformComponent>(), {at, at}, {at, at}, h, false);
  }

  for (auto id : m_Registry.view<DropdownComponent>()) {
    Entity e{id, this};
    const auto &dropdown = e.GetComponent<DropdownComponent>();
    Entity caption = FindDescendantByPath(e, dropdown.CaptionPath);
    if (!caption || !caption.HasComponent<TextComponent>())
      continue;
    const std::string &want = dropdown.HasValidValue() ? dropdown.Options[dropdown.Value] : std::string();
    auto &text = caption.GetComponent<TextComponent>();
    if (text.Text != want)
      text.Text = want;
  }
}

bool Scene::GetDropdownListRect(UUID id, UIScreenRect &out) const {
  CE_PROFILE_FUNCTION();
  auto entityIt = m_EntityMap.find(id);
  const UIScreenRect *rect = GetUIRect(id);
  const UIDrawItem *item = FindUIDrawItem(id);
  if (entityIt == m_EntityMap.end() || !rect || !item || !m_Registry.all_of<DropdownComponent>(entityIt->second))
    return false;

  const auto &d = m_Registry.get<DropdownComponent>(entityIt->second);
  const float height = d.ItemHeight * item->Scale * (float)d.Options.size();
  out.Min = {rect->Min.x, rect->Min.y - height};
  out.Max = {rect->Max.x, rect->Min.y};
  const UICanvasSpace *space = GetCanvasSpace(id);
  const float canvasTop = space ? space->LayoutSize.y : m_UILayoutSize.y;
  if (out.Min.y < 0.0f && rect->Max.y + height <= canvasTop) { // no room below: open upward
    out.Min.y = rect->Max.y;
    out.Max.y = rect->Max.y + height;
  }
  return !d.Options.empty();
}

int Scene::GetDropdownItemAt(UUID id, const glm::vec2 &p) const {
  CE_PROFILE_FUNCTION();
  UIScreenRect list;
  if (!GetDropdownListRect(id, list) || !list.Contains(p))
    return -1;
  const auto &d = m_Registry.get<DropdownComponent>(m_EntityMap.at(id));
  const float itemH = (list.Max.y - list.Min.y) / (float)d.Options.size();
  const int fromTop = (int)((list.Max.y - p.y) / itemH);
  return std::clamp(fromTop, 0, (int)d.Options.size() - 1);
}

void Scene::UpdateUILayout(const glm::vec2 &sizeOverride) {
  CE_PROFILE_FUNCTION();
  DriveUIControls();

  m_UIRects.clear();
  m_UIDrawList.clear();
  m_UIDrawIndex.clear();

  glm::vec2 viewportSize;
  if (m_UIVirtualCanvas) {
    // Fixed design resolution, independent of the editor panel size.
    viewportSize = {1920.0f, 1080.0f};
    for (auto id : m_Registry.view<CanvasComponent>()) {
      viewportSize = m_Registry.get<CanvasComponent>(id).ReferenceResolution;
      break; // first canvas defines the virtual screen
    }
    viewportSize = glm::max(viewportSize, glm::vec2(1.0f));
  } else {
    if (sizeOverride.x > 0.0f && sizeOverride.y > 0.0f) {
      viewportSize = sizeOverride;
    } else {
      if (m_ViewportWidth == 0 || m_ViewportHeight == 0)
        return;
      viewportSize = {(float)m_ViewportWidth, (float)m_ViewportHeight};
    }
  }
  m_UILayoutSize = viewportSize; // the game view: what the rendering camera's canvases fill
  m_CanvasSpaces.clear();
  const Entity primary = GetPrimaryCameraEntity();

  struct Bucket { int32_t SortOrder; std::vector<UIDrawItem> Items; };
  std::vector<Bucket> buckets;

  auto canvasView = m_Registry.view<CanvasComponent>();
  for (auto id : canvasView) {
    Entity canvasEntity{id, this};

    if (canvasEntity.HasComponent<ObjectStateComponent>() &&
        !canvasEntity.GetComponent<ObjectStateComponent>().Active)
      continue;

    const auto &canvas = canvasView.get<CanvasComponent>(id);
    UICanvasSpace space;
    space.Canvas = canvasEntity.GetUUID();

    if (canvas.RenderMode == CanvasRenderMode::WorldSpace) {
      // Sized in canvas units, placed by the entity's Transform, centred on it.
      space.World = true;
      space.LayoutSize = glm::max(canvas.WorldSize, glm::vec2(1.0f));
      space.Scale = 1.0f;
      const float unit = 1.0f / std::max(canvas.PixelsPerUnit, 0.001f);
      space.CanvasToWorld = canvasEntity.GetWorldTransform() *
                            glm::translate(glm::mat4(1.0f), glm::vec3(-space.LayoutSize * 0.5f * unit, 0.0f)) *
                            glm::scale(glm::mat4(1.0f), glm::vec3(unit, unit, 1.0f));
    } else {
      // On a chosen camera, or the primary one. Only the primary camera's canvases are in the
      // game view; the rest lay out against their own camera's shape.
      Entity camera = canvas.RenderCamera != 0 ? GetEntityByUUID(canvas.RenderCamera) : Entity{};
      if (!camera || !camera.HasComponent<CameraComponent>())
        camera = primary;
      const bool onPrimary = !camera || camera == primary;
      space.Camera = camera ? camera.GetUUID() : UUID(0);
      space.VisibleInGame = onPrimary;
      space.LayoutSize = onPrimary ? viewportSize : CameraCanvasLayoutSize(camera, canvas);
      space.Scale = canvas.ComputeScaleFactor(space.LayoutSize);
      space.CanvasToWorld = CameraCanvasToWorld(camera, space.LayoutSize, onPrimary && m_UIVirtualCanvas);
    }
    m_CanvasSpaces[space.Canvas] = space;

    const UIScreenRect rootRect{glm::vec2{0.0f}, space.LayoutSize};
    m_UIRects[canvasEntity.GetUUID()] = rootRect;

    buckets.push_back({canvas.SortOrder, {}});
    std::vector<UIDrawItem> &items = buckets.back().Items; // no push_back until we're done with it

    if (!canvasEntity.HasComponent<RelationshipComponent>())
      continue;

    // A CanvasGroup on the canvas entity itself applies to everything under it.
    const UIGroupState rootGroup = ResolveGroup(canvasEntity, UIGroupState{});

    m_LayoutCanvas = space.Canvas;
    const auto children = canvasEntity.GetComponent<RelationshipComponent>().Children;
    for (UUID childUUID : children)
      if (Entity child = GetEntityByUUID(childUUID))
        UpdateUINodeRecursive(child, rootRect, space.Scale, rootGroup, 0, items);
  }
  // A UI prefab being edited or previewed: a root UI element with no canvas of its own lays out
  // on a stand-in canvas, so it shows. The canvas is only this: never an entity, never saved.
  if (m_IsPrefabScene)
    for (UUID rootID : m_RootEntities) {
      Entity root = GetEntityByUUID(rootID);
      if (!root || !root.HasComponent<RectTransformComponent>() || root.HasComponent<CanvasComponent>())
        continue;
      UICanvasSpace space;
      space.Canvas = UUID(kPrefabCanvasID);
      space.LayoutSize = viewportSize;
      space.Scale = CanvasComponent{}.ComputeScaleFactor(viewportSize);
      space.CanvasToWorld = CameraCanvasToWorld(Entity{}, viewportSize, true);
      m_CanvasSpaces[space.Canvas] = space;
      buckets.push_back({0, {}});
      m_LayoutCanvas = space.Canvas;
      UpdateUINodeRecursive(root, UIScreenRect{glm::vec2(0.0f), space.LayoutSize}, space.Scale, UIGroupState{}, 0,
                            buckets.back().Items);
    }
  m_LayoutCanvas = 0;

  std::stable_sort(buckets.begin(), buckets.end(),
                   [](const Bucket &a, const Bucket &b) { return a.SortOrder < b.SortOrder; });
  for (auto &b : buckets)
    m_UIDrawList.insert(m_UIDrawList.end(), b.Items.begin(), b.Items.end());

  for (uint32_t i = 0; i < m_UIDrawList.size(); ++i)
    m_UIDrawIndex[m_UIDrawList[i].Entity] = i;
}

static bool PassIncludes(UIDrawPass pass, const UICanvasSpace &space); // (below)

void Scene::UpdateUINodeRecursive(Entity entity, const UIScreenRect &parentRect, float canvasScale,
                                  const UIGroupState &parentGroup, UUID inheritedTint,
                                  std::vector<UIDrawItem> &out, const UIScreenRect *clip,
                                  const UIScreenRect *cellRect) {
  CE_PROFILE_FUNCTION();
  if (!entity)
    return;

  if (entity.HasComponent<ObjectStateComponent>() &&
      !entity.GetComponent<ObjectStateComponent>().Active)
    return;

  const UIGroupState group = ResolveGroup(entity, parentGroup);

  // Which selectable's tint colors this node's graphics, and its children's.
  UUID selfTint = inheritedTint, childTint = inheritedTint;
  if (entity.HasComponent<SelectableComponent>()) {
    selfTint = entity.GetUUID();
    if (entity.GetComponent<SelectableComponent>().TintChildren)
      childTint = selfTint;
  }

  UIScreenRect currentRect = parentRect;
  size_t index = SIZE_MAX;
  if (entity.HasComponent<RectTransformComponent>()) {
    // In a Grid Layout, its cell; otherwise from its anchors.
    currentRect = cellRect ? *cellRect : ComputeNodeRect(entity.GetComponent<RectTransformComponent>(), parentRect, canvasScale);
    m_UIRects[entity.GetUUID()] = currentRect;
    // Pre-order: parents draw before children.
    UIDrawItem item{entity.GetUUID(), canvasScale, group.Alpha, group.Interactable,
                    group.BlocksRaycasts, selfTint, m_LayoutCanvas};
    if (clip) {
      item.Clipped = true;
      item.Clip = *clip;
    }
    index = out.size();
    out.push_back(item);
  }

  if (!entity.HasComponent<RelationshipComponent>())
    return;

  // A masking grid cuts its children (and theirs) to its rect, within any outer mask.
  UIScreenRect childClipRect;
  const UIScreenRect *childClip = clip;
  const bool grid = entity.HasComponent<GridLayoutComponent>() && entity.HasComponent<RectTransformComponent>();
  if (grid && entity.GetComponent<GridLayoutComponent>().Mask) {
    childClipRect = currentRect;
    if (clip) {
      childClipRect.Min = glm::max(childClipRect.Min, clip->Min);
      childClipRect.Max = glm::max(glm::min(childClipRect.Max, clip->Max), childClipRect.Min);
    }
    childClip = &childClipRect;
  }

  // (A copy: a script reacting to layout can't be running here, but the list is re-read below.)
  const std::vector<UUID> children = entity.GetComponent<RelationshipComponent>().Children;
  if (grid) {
    std::vector<std::pair<Entity, UIScreenRect>> cells;
    LayoutGrid(entity, currentRect, canvasScale, cells);
    for (auto &[child, cell] : cells)
      UpdateUINodeRecursive(child, currentRect, canvasScale, group, childTint, out, childClip, &cell);
    // Children without a Rect Transform aren't cells.
    for (UUID childUUID : children)
      if (Entity child = GetEntityByUUID(childUUID); child && !child.HasComponent<RectTransformComponent>())
        UpdateUINodeRecursive(child, currentRect, canvasScale, group, childTint, out, childClip);
  } else {
    for (UUID childUUID : children)
      if (Entity child = GetEntityByUUID(childUUID))
        UpdateUINodeRecursive(child, currentRect, canvasScale, group, childTint, out, childClip);
  }
  if (index != SIZE_MAX)
    out[index].SubtreeCount = (uint32_t)(out.size() - index - 1);
}

void Scene::LayoutGrid(Entity entity, const UIScreenRect &rect, float s, std::vector<std::pair<Entity, UIScreenRect>> &cells) {
  CE_PROFILE_FUNCTION();
  auto &g = entity.GetComponent<GridLayoutComponent>();
  std::vector<Entity> children;
  for (UUID childUUID : entity.GetComponent<RelationshipComponent>().Children) {
    Entity child = GetEntityByUUID(childUUID);
    if (!child || !child.HasComponent<RectTransformComponent>())
      continue;
    if (child.HasComponent<ObjectStateComponent>() && !child.GetComponent<ObjectStateComponent>().Active)
      continue; // (a hidden child leaves no gap)
    children.push_back(child);
  }

  const glm::vec2 cell = glm::max(g.CellSize * s, glm::vec2(1.0f));
  const glm::vec2 spacing = glm::max(g.Spacing * s, glm::vec2(0.0f));
  const glm::vec4 pad = glm::max(g.Padding * s, glm::vec4(0.0f)); // left, top, right, bottom
  const glm::vec2 view = glm::max(rect.GetSize(), glm::vec2(0.0f));
  const glm::vec2 avail = view - glm::vec2(pad.x + pad.z, pad.y + pad.w);
  const int n = (int)children.size();

  int cols = 0, rows = 0;
  bool rowMajor = g.StartAxis == GridStartAxis::Horizontal;
  if (n > 0) {
    switch (g.Constraint) {
      case GridConstraint::FixedColumns:
        cols = std::max(g.ConstraintCount, 1);
        rows = (n + cols - 1) / cols;
        break;
      case GridConstraint::FixedRows:
        rows = std::max(g.ConstraintCount, 1);
        cols = (n + rows - 1) / rows;
        break;
      default:
        if (g.ScrollHorizontal && !g.ScrollVertical) { // a sideways strip: rows fill the height
          rows = std::max(1, (int)std::floor((avail.y + spacing.y) / (cell.y + spacing.y)));
          cols = (n + rows - 1) / rows;
        } else {
          cols = std::max(1, (int)std::floor((avail.x + spacing.x) / (cell.x + spacing.x)));
          rows = (n + cols - 1) / cols;
        }
        break;
    }
  }
  const glm::vec2 content{pad.x + pad.z + cols * cell.x + std::max(cols - 1, 0) * spacing.x,
                          pad.y + pad.w + rows * cell.y + std::max(rows - 1, 0) * spacing.y};
  g.ContentSize = content;
  g.ViewSize = view;
  g.LayoutScale = s;

  // Scroll: kept within the content, and only along the axes that scroll.
  const glm::vec2 maxScroll = glm::max(content - view, glm::vec2(0.0f));
  glm::vec2 scroll = glm::clamp(g.Scroll * s, glm::vec2(0.0f), maxScroll);
  if (!g.ScrollHorizontal)
    scroll.x = 0.0f;
  if (!g.ScrollVertical)
    scroll.y = 0.0f;
  g.Scroll = scroll / std::max(s, 0.0001f);

  float alignX = 0.0f;
  if (content.x < view.x && g.Alignment != GridAlignment::Start)
    alignX = (view.x - content.x) * (g.Alignment == GridAlignment::Center ? 0.5f : 1.0f);

  for (int i = 0; i < n; ++i) {
    const int col = rowMajor ? i % cols : i / rows;
    const int row = rowMajor ? i / cols : i % rows;
    const float x0 = rect.Min.x + alignX + pad.x + col * (cell.x + spacing.x) - scroll.x;
    const float top = rect.Max.y - pad.y - row * (cell.y + spacing.y) + scroll.y; // (Y up: rows go down)
    cells.push_back({children[i], UIScreenRect{{x0, top - cell.y}, {x0 + cell.x, top}}});
  }
}

bool Scene::GetScrollbarRects(UUID gridID, int axis, UIScreenRect &track, UIScreenRect &thumb) const {
  auto found = m_EntityMap.find(gridID);
  const UIScreenRect *r = GetUIRect(gridID);
  if (found == m_EntityMap.end() || !r || !m_Registry.all_of<GridLayoutComponent>(found->second))
    return false;
  const auto &g = m_Registry.get<GridLayoutComponent>(found->second);
  if (!g.ShowsBar(axis))
    return false;
  const float w = std::max(g.ScrollbarWidth * g.LayoutScale, 2.0f);
  const bool other = g.ShowsBar(1 - axis); // leave the corner to the other bar
  if (axis == 1)
    track = {{r->Max.x - w, r->Min.y + (other ? w : 0.0f)}, {r->Max.x, r->Max.y}};
  else
    track = {{r->Min.x, r->Min.y}, {r->Max.x - (other ? w : 0.0f), r->Min.y + w}};
  const float length = track.GetSize()[axis];
  const float content = std::max(g.ContentSize[axis], 1.0f), view = g.ViewSize[axis];
  const float thumbLength = std::clamp(length * view / content, std::min(w * 2.0f, length), length);
  const float maxScroll = std::max(content - view, 0.0f);
  const float t = maxScroll > 0.0f ? std::clamp(g.Scroll[axis] * g.LayoutScale / maxScroll, 0.0f, 1.0f) : 0.0f;
  thumb = track;
  if (axis == 1) { // scrolled 0 = the top
    thumb.Max.y = track.Max.y - t * (length - thumbLength);
    thumb.Min.y = thumb.Max.y - thumbLength;
  } else {
    thumb.Min.x = track.Min.x + t * (length - thumbLength);
    thumb.Max.x = thumb.Min.x + thumbLength;
  }
  return true;
}

void Scene::DrawScrollbars(const UIDrawItem &item, UIDrawPass pass) {
  CE_PROFILE_FUNCTION();
  Entity e = GetEntityByUUID(item.Entity);
  const UICanvasSpace *space = GetCanvasSpace(item.Entity);
  if (!e || !space || !e.HasComponent<GridLayoutComponent>() || !PassIncludes(pass, *space))
    return;
  const auto &g = e.GetComponent<GridLayoutComponent>();
  const glm::mat4 toWorld = pass == UIDrawPass::GameScreen ? glm::mat4(1.0f) : space->CanvasToWorld;
  glm::vec4 tint = UITintFor(item);
  if (pass == UIDrawPass::Editor && !space->World && !space->VisibleInGame)
    tint.a *= 0.35f;
  m_UIClip = item.Clipped ? &item.Clip : nullptr; // (the grid's own outer mask)
  for (int axis = 0; axis < 2; ++axis) {
    UIScreenRect track, thumb;
    if (!GetScrollbarRects(item.Entity, axis, track, thumb))
      continue;
    DrawUIQuad(track, g.ScrollbarTrackColor * tint, SpriteFrame{}, (int)e.GetEntityID(), toWorld);
    DrawUIQuad(thumb, g.ScrollbarColor * tint, SpriteFrame{}, (int)e.GetEntityID(), toWorld);
  }
  m_UIClip = nullptr;
}

const UIDrawItem *Scene::FindUIDrawItem(UUID id) const {
  CE_PROFILE_FUNCTION();
  auto it = m_UIDrawIndex.find(id);
  return it != m_UIDrawIndex.end() ? &m_UIDrawList[it->second] : nullptr;
}

const UIScreenRect *Scene::GetUIRect(UUID entityID) const {
  CE_PROFILE_FUNCTION();
  auto it = m_UIRects.find(entityID);
  return it != m_UIRects.end() ? &it->second : nullptr;
}

float Scene::GetUIScale(const UUID &id) const {
  CE_PROFILE_FUNCTION();
  const UIDrawItem *item = FindUIDrawItem(id);
  return (item && item->Scale > 0.0001f) ? item->Scale : 1.0f;
}

Entity Scene::PickUI(const glm::vec3 &rayOrigin, const glm::vec3 &rayDir) {
  CE_PROFILE_FUNCTION();
  std::unordered_map<UUID, std::optional<glm::vec2>> hits; // per canvas, computed once
  for (auto it = m_UIDrawList.rbegin(); it != m_UIDrawList.rend(); ++it) {
    auto [slot, fresh] = hits.try_emplace(it->Canvas);
    if (fresh) {
      glm::vec2 point;
      if (RayToCanvas(it->Entity, rayOrigin, rayDir, point))
        slot->second = point;
    }
    const UIScreenRect *r = GetUIRect(it->Entity);
    if (!slot->second || !r)
      continue;
    const glm::vec2 p = *slot->second;
    if (p.x < r->Min.x || p.x > r->Max.x || p.y < r->Min.y || p.y > r->Max.y || !InsideClip(*it, p))
      continue;
    Entity e = GetEntityByUUID(it->Entity);
    if (e && (e.HasComponent<PanelComponent>() || e.HasComponent<ButtonVisualComponent>() ||
              e.HasComponent<TextComponent>()))
      return e;
  }
  return {};
}
void Scene::MarkDirty() {
  CE_PROFILE_FUNCTION();
  // Only the scene that gets saved: the play copy shares its handle, and what happens while
  // playing (objects created, deleted, switched on and off) is nothing to save.
  auto assetManager = Project::GetActive()->GetEditorAssetManager();
  if (assetManager->IsSaveSource(m_Handle, this))
    assetManager->MarkDirty(m_Handle);
}

Scene::UIElementInfo Scene::GetUIElementInfo(UUID id) const {
  CE_PROFILE_FUNCTION();
  if (!m_EventSystemActive)
    return {};

  UIElementInfo info;
  const UIDrawItem *item = FindUIDrawItem(id);
  const UIScreenRect *r = GetUIRect(id);
  if (!item || !r)
    return info;

  info.Valid = true;
  info.Min = r->Min;
  info.Max = r->Max;
  info.Hovered = EventSystem::Get().IsHovered(id);
  info.Pressed = EventSystem::Get().IsPressed(id);
  info.Selected = EventSystem::Get().GetSelected() == id;
  info.Alpha = item->Alpha;
  info.Interactable = item->Interactable;
  return info;
}

// ---------------------------------------------------------------------------
// UI visual state and drawing
// ---------------------------------------------------------------------------

void Scene::UpdateUITints(float dt) {
  CE_PROFILE_FUNCTION();
  const bool live = m_EventSystemActive;
  const auto &es = EventSystem::Get();

  for (const UIDrawItem &item : m_UIDrawList) {
    Entity e = GetEntityByUUID(item.Entity);
    if (!e || !e.HasComponent<SelectableComponent>())
      continue;
    const auto &s = e.GetComponent<SelectableComponent>();

    // Priority: Disabled > Pressed > Selected > Highlighted > Normal
    glm::vec4 target{1.0f};
    if (s.Transition == UITransition::ColorTint) {
      if (!s.Interactable || !item.Interactable)
        target = s.DisabledTint;
      else if (live && es.IsPressed(item.Entity) && es.IsHovered(item.Entity))
        target = s.PressedTint;
      else if (live && es.GetSelected() == item.Entity)
        target = s.SelectedTint;
      else if (live && es.IsHovered(item.Entity))
        target = s.HighlightedTint;
      else
        target = s.NormalTint;
    }

    auto [it, inserted] = m_UITints.try_emplace(item.Entity, target); // snap on first sight
    if (inserted)
      continue;

    glm::vec4 &cur = it->second;
    if (s.FadeDuration <= 0.0f)
      cur = target;
    else
      cur += (target - cur) * std::min(dt / s.FadeDuration, 1.0f);
  }

  for (auto it = m_UITints.begin(); it != m_UITints.end();)
    it = FindUIDrawItem(it->first) ? std::next(it) : m_UITints.erase(it);
}

glm::vec4 Scene::UITintFor(const UIDrawItem &item) const {
  CE_PROFILE_FUNCTION();
  glm::vec4 tint{1.0f};
  if (item.TintSource != 0) {
    auto it = m_UITints.find(item.TintSource);
    if (it != m_UITints.end())
      tint = it->second;
  }
  tint.a *= item.Alpha; // CanvasGroup alpha
  return tint;
}

// Which canvases a pass draws, and through which matrix: the editor draws every canvas in
// the world (dimming camera canvases the game won't show), the game draws the rendering
// camera's canvases flat over its output and world-space canvases with the world.
static bool PassIncludes(UIDrawPass pass, const UICanvasSpace &space) {
  CE_PROFILE_FUNCTION();
  switch (pass) {
    case UIDrawPass::Editor:     return true;
    case UIDrawPass::GameScreen: return !space.World && space.VisibleInGame;
    case UIDrawPass::GameWorld:  return space.World;
  }
  return false;
}

void Scene::DrawUIList(UIDrawPass pass) {
  CE_PROFILE_FUNCTION();
  // Grids whose scrollbars are still to draw: after their last child, so the bars sit on top.
  std::vector<std::pair<size_t, size_t>> bars; // (draw before this index, grid item)
  auto flushBars = [&](size_t upTo) {
    while (!bars.empty() && bars.back().first <= upTo) {
      DrawScrollbars(m_UIDrawList[bars.back().second], pass);
      bars.pop_back();
    }
  };
  for (size_t index = 0; index < m_UIDrawList.size(); ++index) {
    flushBars(index);
    const UIDrawItem &item = m_UIDrawList[index];
    Entity e = GetEntityByUUID(item.Entity);
    const UIScreenRect *rect = GetUIRect(item.Entity);
    const UICanvasSpace *space = GetCanvasSpace(item.Entity);
    if (!e || !rect || !space || !PassIncludes(pass, *space))
      continue;

    const glm::mat4 toWorld = pass == UIDrawPass::GameScreen ? glm::mat4(1.0f) : space->CanvasToWorld;
    const int id = (int)e.GetEntityID();
    glm::vec4 tint = UITintFor(item);
    if (pass == UIDrawPass::Editor && !space->World && !space->VisibleInGame)
      tint.a *= 0.35f; // on a camera that isn't rendering: shown, but masked
    m_UIClip = item.Clipped ? &item.Clip : nullptr;
    if (item.Clipped && !(item.Clip.IsValid() && rect->Max.x > item.Clip.Min.x && rect->Min.x < item.Clip.Max.x &&
                          rect->Max.y > item.Clip.Min.y && rect->Min.y < item.Clip.Max.y)) {
      m_UIClip = nullptr; // scrolled out of its mask entirely
      if (e.HasComponent<GridLayoutComponent>())
        bars.push_back({index + 1 + item.SubtreeCount, index});
      continue;
    }

    if (e.HasComponent<PanelComponent>()) {
      const auto &p = e.GetComponent<PanelComponent>();
      DrawUIQuad(*rect, p.Color * tint, ResolveSpriteFrame(p.Texture, p.Atlas, p.AtlasRegion), id, toWorld);
    }
    if (e.HasComponent<ButtonVisualComponent>()) {
      const auto &b = e.GetComponent<ButtonVisualComponent>();
      DrawUIQuad(*rect, b.NormalColor * tint, ResolveSpriteFrame(b.Texture, b.Atlas, b.AtlasRegion), id, toWorld);
    }
    if (e.HasComponent<TextComponent>()) // after the backgrounds, so a label sits on its panel/button
      DrawUIText(*rect, e.GetComponent<TextComponent>(), item.Scale, tint, id, toWorld);
    if (e.HasComponent<InputTextComponent>())
      DrawInputText(e, *rect, item, tint, id, toWorld);
    m_UIClip = nullptr;
    if (e.HasComponent<GridLayoutComponent>())
      bars.push_back({index + 1 + item.SubtreeCount, index});
  }
  flushBars(SIZE_MAX);

  DrawOpenDropdown(pass); // last: an open list covers everything
}

void Scene::DrawWorldCanvases() {
  CE_PROFILE_FUNCTION();
  if (m_UIDrawList.empty())
    return;
  // World-space UI stands in the world: what's in front of it covers it (a hand reaching for a
  // panel, a table it's behind). It tests against the meshes' depth without writing its own, so
  // its elements still layer in their order. (The 2D pass draws without depth, over the meshes:
  // what's batched so far goes first, with that.)
  Renderer2D::NextBatch();
  RenderCommand::SetDepthTest(true);
  RenderCommand::SetDepthWrite(false);
  DrawUIList(UIDrawPass::GameWorld);
  Renderer2D::NextBatch();
  RenderCommand::SetDepthTest(false);
  RenderCommand::SetDepthWrite(true);
}

void Scene::DrawOpenDropdown(UIDrawPass pass) {
  CE_PROFILE_FUNCTION();
  if (!m_EventSystemActive)
    return;
  const UUID open = EventSystem::Get().GetOpenDropdown();
  Entity e = open ? GetEntityByUUID(open) : Entity{};
  UIScreenRect list;
  const UIDrawItem *item = open ? FindUIDrawItem(open) : nullptr;
  if (!e || !item || !e.HasComponent<DropdownComponent>() || !GetDropdownListRect(open, list))
    return;
  const UICanvasSpace *space = GetCanvasSpace(open);
  if (!space || !PassIncludes(pass, *space))
    return;
  const glm::mat4 toWorld = pass == UIDrawPass::GameScreen ? glm::mat4(1.0f) : space->CanvasToWorld;

  const auto &d = e.GetComponent<DropdownComponent>();
  const int id = (int)e.GetEntityID();
  const float alpha = item->Alpha;
  m_UIClip = nullptr; // an open list isn't cut by its grid's mask
  auto withAlpha = [&](glm::vec4 c) { c.a *= alpha; return c; };

  DrawUIQuad(list, withAlpha(d.ListColor), SpriteFrame{}, id, toWorld);

  const float itemH = (list.Max.y - list.Min.y) / (float)d.Options.size();
  const int hover = EventSystem::Get().GetDropdownHover();
  for (int i = 0; i < (int)d.Options.size(); ++i) {
    const UIScreenRect row{{list.Min.x, list.Max.y - itemH * (float)(i + 1)}, {list.Max.x, list.Max.y - itemH * (float)i}};
    if (i == hover)
      DrawUIQuad(row, withAlpha(d.ItemHighlightColor), SpriteFrame{}, id, toWorld);
    else if (i == d.Value)
      DrawUIQuad(row, withAlpha(d.ItemSelectedColor), SpriteFrame{}, id, toWorld);

    TextComponent label;
    label.Text = d.Options[i];
    label.Font = d.Font;
    label.FontSize = d.FontSize;
    label.Color = d.TextColor;
    label.VerticalAlignment = TextVerticalAlignment::Middle;
    label.Wrap = false;
    const float pad = d.TextPadding * item->Scale;
    DrawUIText({{row.Min.x + pad, row.Min.y}, {row.Max.x - pad, row.Max.y}}, label, item->Scale,
               glm::vec4(1.0f, 1.0f, 1.0f, alpha), id, toWorld);
  }
}

void Scene::DrawUICanvases(EditorCamera &camera) {
  CE_PROFILE_FUNCTION();

  if (m_UIDrawList.empty())
    return;

  Renderer2D::BeginScene(camera);
  DrawUIList(UIDrawPass::Editor);
  Renderer2D::EndScene();
}

void Scene::DrawUICanvases() {
  CE_PROFILE_FUNCTION();

  if (m_UIDrawList.empty())
    return;

  const glm::mat4 projection =
      glm::ortho(0.0f, m_UILayoutSize.x, 0.0f, m_UILayoutSize.y, -1.0f, 1.0f);

  Renderer2D::BeginScene(projection, glm::mat4(1.0f));
  DrawUIList(UIDrawPass::GameScreen);
  Renderer2D::EndScene();
}

void Scene::RenderView(Framebuffer &target, const glm::mat4 &projection, const glm::mat4 &cameraTransform, uint32_t layers) {
  CE_PROFILE_FUNCTION();
  target.Bind();
  const auto &spec = target.GetSpecification();
  RenderCommand::SetViewport(0, 0, spec.Width, spec.Height);
  // As the primary camera sees: its background and the layers it draws.
  glm::vec4 background{0.0f, 0.0f, 0.0f, 1.0f};
  uint32_t mask = 0xFFFFFFFFu;
  if (Entity cam = GetPrimaryCameraEntity()) {
    background = cam.GetComponent<CameraComponent>().BackgroundColor;
    mask = cam.GetComponent<CameraComponent>().CullingMask;
  }
  if (layers != 0)
    mask = layers;
  RenderCommand::Clear(background);
  m_RenderMask = mask;
  Render3D(projection * glm::inverse(cameraTransform), glm::vec3(cameraTransform[3]));
  Renderer2D::BeginScene(projection, cameraTransform);
  for (auto entityID : GetRootEntities())
    if (Entity root = GetEntityByUUID(entityID))
      DrawEntityRecursive(root, glm::mat4(1.0f));
  DrawWorldCanvases();
  DrawScriptLines();
  Renderer2D::EndScene();
  m_RenderMask = 0xFFFFFFFFu;
}

void Scene::AddScriptLine(const glm::vec3 &a, const glm::vec3 &b, const glm::vec4 &color) {
  if (m_ScriptLines.size() < 200000) // (a runaway loop can't eat the memory)
    m_ScriptLines.push_back({a, b, color});
}

void Scene::DrawScriptLines() {
  for (const ScriptLine &l : m_ScriptLines)
    Renderer2D::DrawLine(l.A, l.B, l.Color, -1);
}

glm::vec2 Scene::CameraCanvasLayoutSize(Entity camera, const CanvasComponent &canvas) const {
  CE_PROFILE_FUNCTION();
  // A camera that isn't rendering has no live output size, so use its own output shape.
  const glm::vec2 ref = glm::max(canvas.ReferenceResolution, glm::vec2(1.0f));
  const auto &cc = camera.GetComponent<CameraComponent>();
  switch (cc.AspectMode) {
    case CameraAspectMode::Pixels:
      return glm::max(cc.Resolution, glm::vec2(1.0f));
    case CameraAspectMode::Ratio:
      return {ref.y * cc.AspectRatio.x / std::max(cc.AspectRatio.y, 0.001f), ref.y};
    default:
      return {ref.y * std::max(cc.Camera.GetAspectRatio(), 0.01f), ref.y};
  }
}

// A camera canvas fills its camera's view. With no usable camera (none, or perspective) it sits
// centred on the world origin instead, as before.
glm::mat4 Scene::CameraCanvasToWorld(Entity camEntity, const glm::vec2 &layoutSize, bool virtualCanvas) const {
  CE_PROFILE_FUNCTION();
  const bool usable = camEntity && camEntity.HasComponent<CameraComponent>() &&
                      camEntity.GetComponent<CameraComponent>().Camera.GetProjectionType() ==
                          SceneCamera::ProjectionType::Orthographic;
  if (virtualCanvas || !usable) {
    const float s = 1.0f / kVirtualPixelsPerUnit;
    return glm::translate(glm::mat4(1.0f), glm::vec3(-layoutSize * 0.5f * s, 0.0f)) *
           glm::scale(glm::mat4(1.0f), glm::vec3(s, s, 1.0f));
  }

  auto &cam = camEntity.GetComponent<CameraComponent>().Camera;
  const glm::mat4 invProj = glm::inverse(cam.GetProjection());
  auto unproject = [&](glm::vec2 ndc) {
    const glm::vec4 p = invProj * glm::vec4(ndc, 0.0f, 1.0f);
    return glm::vec2(p) / p.w;
  };

  // Visible rectangle in camera space; a uniform scale from its vertical extent, so a panel
  // width change can't distort the canvas.
  const glm::vec2 lo = unproject({-1.0f, -1.0f});
  const glm::vec2 hi = unproject({ 1.0f,  1.0f});
  const float s = (hi.y - lo.y) / layoutSize.y;
  const glm::vec2 center = (lo + hi) * 0.5f;
  const glm::vec2 origin = center - layoutSize * s * 0.5f;

  return Entity(camEntity).GetWorldTransform() *
         glm::translate(glm::mat4(1.0f), glm::vec3(origin, 0.0f)) *
         glm::scale(glm::mat4(1.0f), glm::vec3(s, s, 1.0f));
}

bool Scene::ComputeEntityBounds(Entity root, bool includeChildren, glm::vec3 &outMin, glm::vec3 &outMax,
                                const glm::mat4 &space) {
  CE_PROFILE_FUNCTION();
  bool any = false;
  auto add = [&](const glm::vec3 &world) {
    const glm::vec3 p = glm::vec3(space * glm::vec4(world, 1.0f));
    outMin = any ? glm::min(outMin, p) : p;
    outMax = any ? glm::max(outMax, p) : p;
    any = true;
  };
  std::function<void(Entity)> visit = [&](Entity e) {
    if (!e)
      return;
    glm::mat4 canvasToWorld(1.0f);
    const UIScreenRect *rect = e.HasComponent<RectTransformComponent>() && ComputeCanvasToWorld(e.GetUUID(), canvasToWorld)
                                   ? GetUIRect(e.GetUUID()) : nullptr;
    if (rect && !e.HasComponent<CanvasComponent>()) { // a camera canvas spans the screen: not "the object"
      for (glm::vec2 c : {rect->Min, rect->Max, glm::vec2(rect->Min.x, rect->Max.y), glm::vec2(rect->Max.x, rect->Min.y)})
        add(glm::vec3(canvasToWorld * glm::vec4(c, 0.0f, 1.0f)));
    } else if (!rect && e.HasComponent<TransformComponent>()) {
      const glm::mat4 world = e.GetWorldTransform();
      Ref<Mesh> mesh = e.HasComponent<MeshRendererComponent>() ? MeshLibrary::Get(e.GetComponent<MeshRendererComponent>().Mesh) : nullptr;
      if (mesh) {
        const glm::vec3 lo = mesh->GetBoundsMin(), hi = mesh->GetBoundsMax();
        for (int corner = 0; corner < 8; ++corner)
          add(glm::vec3(world * glm::vec4(corner & 1 ? hi.x : lo.x, corner & 2 ? hi.y : lo.y, corner & 4 ? hi.z : lo.z, 1.0f)));
      } else if (e.HasComponent<SpriteRendererComponent>() || e.HasComponent<CircleRendererComponent>() ||
          e.HasComponent<BoxCollider2DComponent>() || e.HasComponent<CircleCollider2DComponent>()) {
        for (glm::vec2 c : {glm::vec2(-0.5f, -0.5f), glm::vec2(0.5f, -0.5f), glm::vec2(0.5f, 0.5f), glm::vec2(-0.5f, 0.5f)})
          add(glm::vec3(world * glm::vec4(c, 0.0f, 1.0f)));
      } else {
        add(glm::vec3(world[3]));
      }
    }
    if (includeChildren)
      for (UUID child : std::vector<UUID>(e.GetComponent<RelationshipComponent>().Children))
        visit(GetEntityByUUID(child));
  };
  visit(root);
  return any;
}

void Scene::PreparePreview() {
  CE_PROFILE_FUNCTION();
  UpdateTransforms();
  m_UIVirtualCanvas = true; // no game camera in an asset: the UI sits on its virtual canvas
  UpdateUILayout();
}

void Scene::RenderPreview(const glm::mat4 &projection, const glm::mat4 &cameraTransform) {
  CE_PROFILE_FUNCTION();
  PreparePreview();
  Render3D(projection * glm::inverse(cameraTransform), glm::vec3(cameraTransform[3]));
  Renderer2D::BeginScene(projection, cameraTransform);
  for (auto entityID : GetRootEntities())
    if (Entity root = GetEntityByUUID(entityID))
      DrawEntityRecursive(root, glm::mat4(1.0f));
  DrawUIList(UIDrawPass::Editor);
  Renderer2D::EndScene();
}

const UICanvasSpace *Scene::GetCanvasSpace(UUID uiEntity) const {
  CE_PROFILE_FUNCTION();
  UUID canvas = uiEntity;
  if (!m_CanvasSpaces.contains(canvas)) {
    const UIDrawItem *item = FindUIDrawItem(uiEntity);
    if (!item)
      return nullptr;
    canvas = item->Canvas;
  }
  auto it = m_CanvasSpaces.find(canvas);
  return it != m_CanvasSpaces.end() ? &it->second : nullptr;
}

bool Scene::ComputeCanvasToWorld(UUID uiEntity, glm::mat4 &out) const {
  CE_PROFILE_FUNCTION();
  const UICanvasSpace *space = GetCanvasSpace(uiEntity);
  if (!space)
    return false;
  out = space->CanvasToWorld;
  return true;
}

static bool RayOntoCanvasPlane(const glm::mat4 &toWorld, const glm::vec3 &origin, const glm::vec3 &dir, glm::vec2 &out) {
  CE_PROFILE_FUNCTION();
  const glm::vec3 planePoint = glm::vec3(toWorld * glm::vec4(0, 0, 0, 1));
  const glm::vec3 planeNormal = glm::normalize(glm::vec3(toWorld * glm::vec4(0, 0, 1, 0)));
  const float denom = glm::dot(planeNormal, dir);
  if (std::abs(denom) < 1e-6f)
    return false; // edge-on
  const float t = glm::dot(planeNormal, planePoint - origin) / denom;
  const glm::vec4 local = glm::inverse(toWorld) * glm::vec4(origin + dir * t, 1.0f);
  out = {local.x, local.y};
  return true;
}

bool Scene::RayToCanvas(UUID uiEntity, const glm::vec3 &origin, const glm::vec3 &dir, glm::vec2 &out) const {
  CE_PROFILE_FUNCTION();
  const UICanvasSpace *space = GetCanvasSpace(uiEntity);
  return space && RayOntoCanvasPlane(space->CanvasToWorld, origin, dir, out);
}

bool Scene::ViewToCanvas(UUID uiEntity, const glm::vec2 &viewPixel, glm::vec2 &out) const {
  CE_PROFILE_FUNCTION();
  const UICanvasSpace *space = GetCanvasSpace(uiEntity);
  if (!space)
    return false;
  if (!space->World) {
    out = viewPixel; // camera canvases are laid out in the game view's pixels
    return true;
  }
  const glm::vec2 ndc = viewPixel / glm::max(m_GameViewSize, glm::vec2(1.0f)) * 2.0f - 1.0f;
  const glm::mat4 inv = glm::inverse(m_GameViewProjection);
  glm::vec4 n = inv * glm::vec4(ndc, -1.0f, 1.0f), f = inv * glm::vec4(ndc, 1.0f, 1.0f);
  n /= n.w;
  f /= f.w;
  return RayOntoCanvasPlane(space->CanvasToWorld, glm::vec3(n), glm::vec3(f - n), out);
}

void Scene::DrawUIQuad(const UIScreenRect &rect, const glm::vec4 &color, const SpriteFrame &frame, int entityID, const glm::mat4 &canvasToWorld) {
  CE_PROFILE_FUNCTION();
  glm::vec2 lo = rect.Min, hi = rect.Max;
  SpriteFrame clipped = frame;
  if (m_UIClip) { // cut to the mask, and the image's UVs with it
    const glm::vec2 full = rect.Max - rect.Min;
    if (full.x <= 0.0f || full.y <= 0.0f)
      return;
    lo = glm::max(lo, m_UIClip->Min);
    hi = glm::min(hi, m_UIClip->Max);
    const glm::vec2 uv = frame.UVMax - frame.UVMin;
    clipped.UVMin = frame.UVMin + uv * (lo - rect.Min) / full;
    clipped.UVMax = frame.UVMin + uv * (hi - rect.Min) / full;
  }
  const glm::vec2 size = hi - lo;
  if (size.x <= 0.0f || size.y <= 0.0f)
    return;

  const glm::vec2 center = (lo + hi) * 0.5f;
  const glm::mat4 transform =
      canvasToWorld *
      glm::translate(glm::mat4(1.0f), glm::vec3(center, 0.0f)) *
      glm::scale(glm::mat4(1.0f), glm::vec3(size, 1.0f));

  Renderer2D::DrawQuad(transform, clipped, color, 1.0f, entityID);
}

// The text's font, or the engine default when it has none (or the handle no longer resolves).
static Ref<Font> ResolveFont(AssetHandle handle) {
  CE_PROFILE_FUNCTION();
  auto assetManager = Project::GetActive()->GetEditorAssetManager();
  if (handle != 0 && assetManager->GetAssetType(handle) == AssetType::Font)
    if (Ref<Font> font = std::static_pointer_cast<Font>(assetManager->GetAsset(handle)))
      return font;
  const AssetHandle fallback = assetManager->GetDefaultFont();
  return fallback ? std::static_pointer_cast<Font>(assetManager->GetAsset(fallback)) : nullptr;
}

void Scene::DrawUIText(const UIScreenRect &rect, const TextComponent &text, float canvasScale,
                       const glm::vec4 &tint, int entityID, const glm::mat4 &canvasToWorld) {
  CE_PROFILE_FUNCTION();
  if (text.Text.empty())
    return;
  Ref<Font> font = ResolveFont(text.Font);
  if (!font || !font->GetAtlasTexture())
    return;

  // Rects are already in canvas-scaled pixels, so sizes in canvas units scale the same way.
  TextLayoutSettings settings;
  settings.FontSize = text.FontSize * canvasScale;
  settings.BoxSize = rect.Max - rect.Min;
  settings.Alignment = text.Alignment;
  settings.VerticalAlignment = text.VerticalAlignment;
  settings.Wrap = text.Wrap;
  settings.LineSpacing = text.LineSpacing;
  settings.CharacterSpacing = text.CharacterSpacing * canvasScale;

  if (text.AutoSize)
    settings.FontSize = FitFontSize(*font, text.Text, settings, text.MinFontSize * canvasScale,
                                    text.MaxFontSize * canvasScale);

  const TextLayoutResult layout = LayoutText(*font, text.Text, settings);
  const glm::vec4 color = text.Color * tint;
  const Ref<Texture2D> &atlas = font->GetAtlasTexture();

  for (const PositionedGlyph &g : layout.Glyphs) {
    glm::vec2 lo = rect.Min + g.Min, hi = rect.Min + g.Max;
    glm::vec2 uvMin = g.UVMin, uvMax = g.UVMax;
    if (m_UIClip) { // cut to the mask
      const glm::vec2 full = hi - lo;
      if (full.x <= 0.0f || full.y <= 0.0f)
        continue;
      const glm::vec2 a = glm::max(lo, m_UIClip->Min), b = glm::min(hi, m_UIClip->Max);
      if (b.x <= a.x || b.y <= a.y)
        continue;
      const glm::vec2 uv = g.UVMax - g.UVMin;
      uvMin = g.UVMin + uv * (a - lo) / full;
      uvMax = g.UVMin + uv * (b - lo) / full;
      lo = a, hi = b;
    }
    const glm::vec2 size = hi - lo;
    const glm::vec2 center = (lo + hi) * 0.5f;
    const glm::mat4 transform = canvasToWorld *
                                glm::translate(glm::mat4(1.0f), glm::vec3(center, 0.0f)) *
                                glm::scale(glm::mat4(1.0f), glm::vec3(size, 1.0f));
    Renderer2D::DrawQuad(transform, atlas, uvMin, uvMax, color, 1.0f, entityID);
  }
}

// ---------------------------------------------------------------------------
// Input Text
// ---------------------------------------------------------------------------

// How an Input Text lays out its single line, in canvas-scaled pixels (the rect's size and the
// item's scale): the inner box (inside the padding) and the layout settings for its text.
static bool InputTextLayout(const InputTextComponent &it, const UIScreenRect &rect, float scale, Ref<Font> &font,
                            UIScreenRect &inner, TextLayoutSettings &settings) {
  font = ResolveFont(it.Font);
  if (!font)
    return false;
  inner = {rect.Min + it.Padding * scale, rect.Max - it.Padding * scale};
  settings.FontSize = it.FontSize * scale;
  settings.BoxSize = {1.0e6f, std::max(inner.Max.y - inner.Min.y, 1.0f)};
  settings.Alignment = TextAlignment::Left;
  settings.VerticalAlignment = TextVerticalAlignment::Middle;
  settings.Wrap = false;
  return true;
}

static float TextAdvance(const Font &font, std::string_view text, TextLayoutSettings settings) {
  if (text.empty())
    return 0.0f;
  settings.MeasureOnly = true;
  return LayoutText(font, text, settings).Size.x;
}

// Where the text starts, left of the inner box: aligned while it fits, scrolled once it doesn't.
static float InputTextStart(const InputTextComponent &it, const UIScreenRect &inner, float width) {
  const float room = inner.Max.x - inner.Min.x;
  if (width <= room && it.Scroll <= 0.0f) {
    if (it.Alignment == TextAlignment::Center)
      return inner.Min.x + (room - width) * 0.5f;
    if (it.Alignment == TextAlignment::Right)
      return inner.Max.x - width;
  }
  return inner.Min.x - it.Scroll;
}

// What an Input Text shows: its text, or a * for each character of a password.
static std::string InputTextShown(const InputTextComponent &it) {
  if (!it.Password)
    return it.Text;
  std::string shown;
  for (unsigned char c : it.Text)
    if ((c & 0xC0) != 0x80)
      shown += '*';
  return shown;
}

// A byte offset into the text, as an offset into what's shown.
static size_t InputTextShownIndex(const InputTextComponent &it, size_t index) {
  index = std::min(index, it.Text.size());
  if (!it.Password)
    return index;
  size_t n = 0;
  for (size_t i = 0; i < index; ++i)
    if (((unsigned char)it.Text[i] & 0xC0) != 0x80)
      ++n;
  return n;
}

static int ClampToCharacter(const std::string &text, int index) {
  index = std::clamp(index, 0, (int)text.size());
  while (index > 0 && index < (int)text.size() && ((unsigned char)text[index] & 0xC0) == 0x80)
    --index;
  return index;
}

int Scene::GetInputTextIndexAt(UUID id, const glm::vec2 &p) const {
  CE_PROFILE_FUNCTION();
  auto found = m_EntityMap.find(id);
  const UIScreenRect *rect = GetUIRect(id);
  const UIDrawItem *item = FindUIDrawItem(id);
  if (found == m_EntityMap.end() || !rect || !item || !m_Registry.all_of<InputTextComponent>(found->second))
    return -1;
  const auto &it = m_Registry.get<InputTextComponent>(found->second);
  Ref<Font> font;
  UIScreenRect inner;
  TextLayoutSettings settings;
  if (!InputTextLayout(it, *rect, item->Scale, font, inner, settings))
    return -1;
  const std::string shown = InputTextShown(it);
  const float x = p.x - InputTextStart(it, inner, TextAdvance(*font, shown, settings));
  // The boundary nearest x: walk the characters, halfway across each one.
  float before = 0.0f;
  for (size_t i = 0; i < it.Text.size();) {
    size_t next = i + 1;
    while (next < it.Text.size() && ((unsigned char)it.Text[next] & 0xC0) == 0x80)
      ++next;
    const float after = TextAdvance(*font, std::string_view(shown).substr(0, InputTextShownIndex(it, next)), settings);
    if (x < (before + after) * 0.5f)
      return (int)i;
    before = after;
    i = next;
  }
  return (int)it.Text.size();
}

float Scene::GetInputTextAdvance(UUID id, int index) const {
  CE_PROFILE_FUNCTION();
  auto found = m_EntityMap.find(id);
  const UIScreenRect *rect = GetUIRect(id);
  const UIDrawItem *item = FindUIDrawItem(id);
  if (found == m_EntityMap.end() || !rect || !item || !m_Registry.all_of<InputTextComponent>(found->second))
    return 0.0f;
  const auto &it = m_Registry.get<InputTextComponent>(found->second);
  Ref<Font> font;
  UIScreenRect inner;
  TextLayoutSettings settings;
  if (!InputTextLayout(it, *rect, item->Scale, font, inner, settings))
    return 0.0f;
  const std::string shown = InputTextShown(it);
  return TextAdvance(*font, std::string_view(shown).substr(0, InputTextShownIndex(it, ClampToCharacter(it.Text, index))), settings);
}

void Scene::DrawInputText(Entity e, const UIScreenRect &rect, const UIDrawItem &item, const glm::vec4 &tint, int id,
                          const glm::mat4 &toWorld) {
  CE_PROFILE_FUNCTION();
  auto &it = e.GetComponent<InputTextComponent>();
  Ref<Font> font;
  UIScreenRect inner;
  TextLayoutSettings settings;
  if (!InputTextLayout(it, rect, item.Scale, font, inner, settings) || inner.Max.x <= inner.Min.x)
    return;
  const bool editing = m_IsRunning && m_EventSystemActive && EventSystem::Get().GetEditingInput() == e.GetUUID();
  it.Caret = ClampToCharacter(it.Text, it.Caret);
  it.Anchor = ClampToCharacter(it.Text, it.Anchor);

  // Scrolled so the caret stays in view while editing; from the start otherwise.
  const std::string shown = InputTextShown(it);
  auto advance = [&](int index) {
    return TextAdvance(*font, std::string_view(shown).substr(0, InputTextShownIndex(it, (size_t)index)), settings);
  };
  const float width = TextAdvance(*font, shown, settings);
  const float room = inner.Max.x - inner.Min.x;
  if (editing) {
    const float caretX = advance(it.Caret);
    if (caretX - it.Scroll > room)
      it.Scroll = caretX - room;
    if (caretX - it.Scroll < 0.0f)
      it.Scroll = caretX;
    it.Scroll = std::clamp(it.Scroll, 0.0f, std::max(width - room + 2.0f, 0.0f));
  } else {
    it.Scroll = 0.0f;
  }
  const float start = InputTextStart(it, inner, width);

  // Everything inside the padding (and the item's own mask).
  UIScreenRect clip = inner;
  if (m_UIClip)
    clip = {glm::max(clip.Min, m_UIClip->Min), glm::min(clip.Max, m_UIClip->Max)};
  if (clip.Max.x <= clip.Min.x || clip.Max.y <= clip.Min.y)
    return;
  const UIScreenRect *outerClip = m_UIClip;
  m_UIClip = &clip;

  const float lineH = std::min(settings.FontSize * 1.25f, inner.Max.y - inner.Min.y);
  const float midY = (inner.Min.y + inner.Max.y) * 0.5f;
  if (editing && it.Caret != it.Anchor) {
    const int lo = std::min(it.Caret, it.Anchor), hi = std::max(it.Caret, it.Anchor);
    const float x0 = start + advance(lo);
    const float x1 = start + advance(hi);
    DrawUIQuad({{x0, midY - lineH * 0.5f}, {x1, midY + lineH * 0.5f}}, it.SelectionColor * tint, SpriteFrame{}, id, toWorld);
  }

  TextComponent label;
  label.Font = it.Font;
  label.FontSize = it.FontSize;
  label.VerticalAlignment = TextVerticalAlignment::Middle;
  label.Wrap = false;
  label.Text = it.Text.empty() ? it.Placeholder : shown;
  label.Color = it.Text.empty() ? it.PlaceholderColor : it.TextColor;
  DrawUIText({{start, inner.Min.y}, {start + 1.0e6f, inner.Max.y}}, label, item.Scale, tint, id, toWorld);

  if (editing && EventSystem::Get().IsCaretShown()) {
    const float x = start + advance(it.Caret);
    const float w = std::max(1.0f, settings.FontSize * 0.07f);
    DrawUIQuad({{x - w * 0.5f, midY - lineH * 0.5f}, {x + w * 0.5f, midY + lineH * 0.5f}}, it.CaretColor * tint, SpriteFrame{},
               id, toWorld);
  }
  m_UIClip = outerClip;
}

// ---------------------------------------------------------------------------
// Event system / UI creation helpers
// ---------------------------------------------------------------------------

Entity Scene::FindEventSystem() {
  CE_PROFILE_FUNCTION();
  for (auto id : m_Registry.view<EventSystemComponent>()) {
    Entity e{id, this};
    if (!e.HasComponent<ObjectStateComponent>() || e.GetComponent<ObjectStateComponent>().Active)
      return e;
  }
  return {};
}

Entity Scene::EnsureEventSystem() {
  CE_PROFILE_FUNCTION();
  if (Entity e = FindEventSystem())
    return e;
  UUID parent = 0;
  if (m_IsPrefabScene && !m_RootEntities.empty())
    parent = m_RootEntities[0];

  Entity e = CreateEntity("EventSystem", parent);
  e.AddComponent<EventSystemComponent>();
  return e;
}

Entity Scene::FindOrCreateCanvas() {
  CE_PROFILE_FUNCTION();
  auto view = m_Registry.view<CanvasComponent>();
  for (auto e : view)
    return Entity{e, this}; // first canvas found
  return CreateCanvas();
}

void Scene::SetUIInput(const UIInputFrame &f) {
  CE_PROFILE_FUNCTION();
  if (m_IsRunning)
    EventSystem::Get().SetInput(f);
}

bool Scene::IsPointerOverUI() const {
  CE_PROFILE_FUNCTION();
  if (m_EventSystemActive) {
    return EventSystem::Get().IsPointerOverUI();
  }

  return false;
}

UUID Scene::GetSelectedUI() const {
  CE_PROFILE_FUNCTION();
  if (m_EventSystemActive) {
    return EventSystem::Get().GetSelected();
  }

  return UUID(0);
}

void Scene::SetSelectedUI(Entity e) {
  CE_PROFILE_FUNCTION();
  if (m_EventSystemActive) {
    EventSystem::Get().SetSelected(e ? e.GetUUID() : UUID(0));
  }
}

Entity Scene::FindOwningCanvas(Entity entity) {
  CE_PROFILE_FUNCTION();
  // The step limit guards against a corrupted (cyclic) parent chain.
  size_t steps = 0;
  const size_t maxSteps = m_EntityMap.size();

  while (entity && steps++ <= maxSteps) {
    if (entity.HasComponent<CanvasComponent>())
      return entity;

    if (!entity.HasComponent<RelationshipComponent>())
      break;

    const UUID parentID = entity.GetComponent<RelationshipComponent>().Parent;
    if (parentID == 0)
      break;

    entity = GetEntityByUUID(parentID);
  }

  return {};
}

bool Scene::IsUnderCanvas(Entity entity) {
  CE_PROFILE_FUNCTION();
  return static_cast<bool>(FindOwningCanvas(entity)) || IsOnPrefabCanvas(entity);
}

bool Scene::IsOnPrefabCanvas(Entity entity) {
  if (!m_IsPrefabScene || !entity || FindOwningCanvas(entity))
    return false;
  Entity top = entity;
  for (size_t steps = 0; steps <= m_EntityMap.size(); ++steps) {
    const UUID parent = top.HasComponent<RelationshipComponent>() ? top.GetComponent<RelationshipComponent>().Parent : UUID(0);
    Entity up = parent ? GetEntityByUUID(parent) : Entity{};
    if (!up)
      break;
    top = up;
  }
  return top.HasComponent<RectTransformComponent>();
}

Entity Scene::CreateUIElement(const std::string &name, Entity parent) {
  CE_PROFILE_FUNCTION();
  if (!parent || !IsUnderCanvas(parent))
    parent = FindOrCreateCanvas();

  if (!m_IsPrefabScene) // (a prefab gets its input from the scene it's placed in)
    EnsureEventSystem();

  Entity element = CreateEntity(name, parent.GetUUID());

  // CreateEntityWithUUID only sets Parent, so link it into the Children list
  // or layout and drawing will never reach it.
  parent.GetComponent<RelationshipComponent>().Children.push_back(element.GetUUID());

  element.AddComponent<RectTransformComponent>(); // defaults: centered, 160x48
  return element;
}

Entity Scene::CreateCanvas(const std::string &name, UUID parent) {
  CE_PROFILE_FUNCTION();
  Entity canvas = CreateEntity(name.empty() ? "Canvas" : name, parent);
  canvas.AddComponent<CanvasComponent>();
  auto &rt = canvas.AddComponent<RectTransformComponent>();
  rt.ApplyAnchorPreset(UIAnchorPreset::StretchAll);
  rt.Size = {0.0f, 0.0f};

  if (!m_IsPrefabScene)
    EnsureEventSystem(); // like Unity: creating UI makes sure input exists
  return canvas;
}

Entity Scene::CreatePanel(UUID parent) {
  CE_PROFILE_FUNCTION();
  Entity parentEntity = GetEntityByUUID(parent);
  Entity panel = CreateUIElement("Panel", parentEntity);

  // Panels fill their parent by default, like Unity.
  auto &rt = panel.GetComponent<RectTransformComponent>();
  rt.ApplyAnchorPreset(UIAnchorPreset::StretchAll);
  rt.Size = {0.0f, 0.0f};

  panel.AddComponent<PanelComponent>();
  return panel;
}

Entity Scene::CreateGridLayout(UUID parent) {
  CE_PROFILE_FUNCTION();
  Entity grid = CreateUIElement("Grid", GetEntityByUUID(parent));
  grid.GetComponent<RectTransformComponent>().Size = {460.0f, 320.0f};
  grid.AddComponent<PanelComponent>().Color = {0.12f, 0.12f, 0.14f, 0.9f};
  grid.AddComponent<GridLayoutComponent>();
  return grid;
}

Entity Scene::CreateButton(UUID parent) {
  CE_PROFILE_FUNCTION();
  Entity parentEntity = GetEntityByUUID(parent);
  Entity button = CreateUIElement("Button", parentEntity);

  // RectTransform defaults (centered, 160x48) match Unity's default button size.
  button.AddComponent<ButtonVisualComponent>();
  button.AddComponent<SelectableComponent>();

  // A centred label that fills the button (tinted with it when the Selectable tints children).
  Entity label = CreateUIElement("Text", button);
  auto &rt = label.GetComponent<RectTransformComponent>();
  rt.ApplyAnchorPreset(UIAnchorPreset::StretchAll);
  rt.Size = {0.0f, 0.0f};
  auto &text = label.AddComponent<TextComponent>();
  text.Text = "Button";
  text.Alignment = TextAlignment::Center;
  text.VerticalAlignment = TextVerticalAlignment::Middle;
  return button;
}

Entity Scene::CreateSlider(UUID parent) {
  CE_PROFILE_FUNCTION();
  Entity parentEntity = GetEntityByUUID(parent);
  Entity slider = CreateUIElement("Slider", parentEntity);
  slider.GetComponent<RectTransformComponent>().Size = {160.0f, 20.0f};
  slider.AddComponent<SliderComponent>();
  slider.AddComponent<SelectableComponent>().TintChildren = true; // the handle shows hover/press

  // Children are linked by name (SliderComponent::FillPath / HandlePath), Unity's layout.
  auto child = [&](const std::string &name, Entity under) {
    Entity e = CreateEntity(name, under.GetUUID());
    under.GetComponent<RelationshipComponent>().Children.push_back(e.GetUUID());
    auto &rt = e.AddComponent<RectTransformComponent>();
    rt.ApplyAnchorPreset(UIAnchorPreset::StretchAll);
    rt.Size = {0.0f, 0.0f};
    return e;
  };

  Entity background = child("Background", slider);
  background.GetComponent<RectTransformComponent>().Size = {0.0f, -8.0f}; // a thinner track
  background.AddComponent<PanelComponent>().Color = {0.85f, 0.85f, 0.85f, 1.0f};

  Entity fillArea = child("Fill Area", slider);
  fillArea.GetComponent<RectTransformComponent>().Size = {-20.0f, -8.0f}; // ends under the handle's centre
  Entity fill = child("Fill", fillArea);
  fill.AddComponent<PanelComponent>().Color = {0.35f, 0.6f, 1.0f, 1.0f};

  Entity handleArea = child("Handle Slide Area", slider);
  handleArea.GetComponent<RectTransformComponent>().Size = {-20.0f, 0.0f}; // keeps the handle inside at 0 and 1
  Entity handle = child("Handle", handleArea);
  auto &handleRT = handle.GetComponent<RectTransformComponent>();
  handleRT.Size = {20.0f, 0.0f};
  handle.AddComponent<PanelComponent>().Color = {1.0f, 1.0f, 1.0f, 1.0f};

  DriveUIControls(); // place fill/handle now, not next frame
  return slider;
}

Entity Scene::CreateDropdown(UUID parent) {
  CE_PROFILE_FUNCTION();
  Entity parentEntity = GetEntityByUUID(parent);
  Entity dropdown = CreateUIElement("Dropdown", parentEntity);
  dropdown.GetComponent<RectTransformComponent>().Size = {160.0f, 30.0f};
  dropdown.AddComponent<PanelComponent>().Color = {1.0f, 1.0f, 1.0f, 1.0f};
  dropdown.AddComponent<SelectableComponent>();
  dropdown.AddComponent<DropdownComponent>();

  auto label = [&](const std::string &name, const std::string &text, glm::vec2 size, glm::vec2 pos,
                   TextAlignment align) {
    Entity e = CreateEntity(name, dropdown.GetUUID());
    dropdown.GetComponent<RelationshipComponent>().Children.push_back(e.GetUUID());
    auto &rt = e.AddComponent<RectTransformComponent>();
    rt.ApplyAnchorPreset(UIAnchorPreset::StretchAll);
    rt.Size = size;
    rt.Position = pos;
    auto &t = e.AddComponent<TextComponent>();
    t.Text = text;
    t.FontSize = 20.0f;
    t.Alignment = align;
    t.VerticalAlignment = TextVerticalAlignment::Middle;
    t.Wrap = false;
    return e;
  };
  label("Label", "", {-40.0f, 0.0f}, {-10.0f, 0.0f}, TextAlignment::Left); // caption, kept in sync
  label("Arrow", "v", {-130.0f, 0.0f}, {65.0f, 0.0f}, TextAlignment::Center);

  DriveUIControls(); // fill the caption now
  return dropdown;
}

Entity Scene::CreateInputText(UUID parent) {
  CE_PROFILE_FUNCTION();
  Entity parentEntity = GetEntityByUUID(parent);
  Entity input = CreateUIElement("Input Text", parentEntity);
  input.GetComponent<RectTransformComponent>().Size = {240.0f, 36.0f};
  input.AddComponent<PanelComponent>().Color = {1.0f, 1.0f, 1.0f, 1.0f};
  input.AddComponent<SelectableComponent>();
  auto &it = input.AddComponent<InputTextComponent>();
  it.FontSize = 20.0f;
  return input;
}

Entity Scene::CreateText(UUID parent) {
  CE_PROFILE_FUNCTION();
  Entity parentEntity = GetEntityByUUID(parent);
  Entity text = CreateUIElement("Text", parentEntity);
  text.AddComponent<TextComponent>();
  return text;
}

// ---------------------------------------------------------------------------
// Entities
// ---------------------------------------------------------------------------

void Scene::DeleteRuntimeEntity(Entity entity) {
  CE_PROFILE_FUNCTION();
  if (!entity)
    return;
  // By UUID: the same object can be destroyed twice (two clicks, two scripts), and the second
  // run must find nothing.
  const UUID id = entity.GetUUID();
  m_SceneCommandQueue.push_back([this, id]() {
    Entity root = GetEntityByUUID(id);
    if (!root || std::find(m_DeletedEntities.begin(), m_DeletedEntities.end(), id) != m_DeletedEntities.end())
      return;
    // The whole subtree at once: one level a frame left children (and their scripts) running
    // for a frame under a parent that was already gone.
    std::vector<Entity> subtree;
    std::function<void(Entity)> collect = [&](Entity e) {
      subtree.push_back(e);
      for (UUID child : std::vector<UUID>(e.GetComponent<RelationshipComponent>().Children))
        if (Entity c = GetEntityByUUID(child))
          collect(c);
    };
    collect(root);

    // Out of its parent's children, so nothing walks into it after this frame.
    if (Entity parent = GetEntityByUUID(root.GetComponent<RelationshipComponent>().Parent)) {
      auto &siblings = parent.GetComponent<RelationshipComponent>().Children;
      siblings.erase(std::remove(siblings.begin(), siblings.end(), id), siblings.end());
    }

    for (Entity e : subtree) {
      if (e.HasComponent<BoxCollider2DComponent>() || e.HasComponent<CircleCollider2DComponent>())
        Physics::Get().EnableCollider(e, false);
      if (e.HasComponent<Rigidbody2DComponent>() || e.HasComponent<Rigidbody3DComponent>())
        Physics::Get().EnableRigidbody(e, false);
    }
    // Every script's OnDestroy runs while the whole subtree still exists.
    for (Entity e : subtree)
      if (GetEntityByUUID(e.GetUUID()) && e.HasComponent<ScriptComponentContainer>())
        ScriptEngine::GetMutable().DeleteEntity(e);
    for (Entity e : subtree)
      if (std::find(m_DeletedEntities.begin(), m_DeletedEntities.end(), e.GetUUID()) == m_DeletedEntities.end())
        m_DeletedEntities.push_back(e.GetUUID());
  });
}

void Scene::DeleteRuntimeEntities() {
  CE_PROFILE_FUNCTION();
  m_SceneCommandQueue.push_back([this]() {
    for (auto &entityID : m_DeletedEntities) {
      Entity e = this->GetEntityByUUID(entityID);
      if (!e)
        continue;
      m_EntityMap.erase(entityID);
      m_RootEntities.erase(std::remove(m_RootEntities.begin(), m_RootEntities.end(), entityID),
                           m_RootEntities.end());
      m_Registry.destroy(e);
    }
    m_DeletedEntities.clear();
  });
}

void Scene::DeleteEditTimeEntity(Entity entity) {
  CE_PROFILE_FUNCTION();
  if (!entity || !m_Registry.valid(entity))
    return;

  // Copied out: destroying children can move this entity's components in the registry,
  // so no reference into it survives past this point.
  const UUID entityID = entity.GetUUID();
  const UUID parentID = entity.GetComponent<RelationshipComponent>().Parent;
  const std::vector<UUID> children = entity.GetComponent<RelationshipComponent>().Children;

  // Record the deletion on the nearest prefab instance root, if any.
  UUID rootID = parentID;
  for (int guard = 0; rootID != 0 && guard < 256; ++guard) {
    Entity ancestor = GetEntityByUUID(rootID);
    if (!ancestor)
      break;
    if (ancestor.HasComponent<PrefabLinkComponent>()) {
      ancestor.GetComponent<PrefabLinkComponent>().DeletedEntities.push_back(entity.GetComponent<NameComponent>().Name);
      break;
    }
    rootID = ancestor.GetComponent<RelationshipComponent>().Parent;
  }

  for (UUID child : children)
    DeleteEditTimeEntity(GetEntityByUUID(child));

  // Unlink from the parent. Leaving the ID in its Children made the next save serialize a
  // destroyed entity and crash.
  if (Entity parent = GetEntityByUUID(parentID)) {
    auto &siblings = parent.GetComponent<RelationshipComponent>().Children;
    siblings.erase(std::remove(siblings.begin(), siblings.end(), entityID), siblings.end());
  }

  m_EntityMap.erase(entityID);
  m_RootEntities.erase(std::remove(m_RootEntities.begin(), m_RootEntities.end(), entityID), m_RootEntities.end());
  m_Registry.destroy(entity);
}

void Scene::DestroyEntityRaw(UUID id) {
  CE_PROFILE_FUNCTION();
  auto it = m_EntityMap.find(id);
  if (it == m_EntityMap.end())
    return;
  const entt::entity handle = it->second;
  m_EntityMap.erase(it);
  m_RootEntities.erase(std::remove(m_RootEntities.begin(), m_RootEntities.end(), id), m_RootEntities.end());
  if (m_Registry.valid(handle))
    m_Registry.destroy(handle);
}

void Scene::SetRootOrder(const std::vector<UUID> &roots) {
  CE_PROFILE_FUNCTION();
  std::vector<UUID> ordered;
  for (UUID id : roots)
    if (m_EntityMap.contains(id) && GetEntityByUUID(id).GetComponent<RelationshipComponent>().Parent == 0)
      ordered.push_back(id);
  // Anything at the root that the list didn't mention keeps its place at the end, if it really
  // is a root. (Undo recreates entities as roots before relinking them; a child that slipped
  // back in here was listed twice, once at the root, drawn at its local position.)
  for (UUID id : m_RootEntities)
    if (std::find(ordered.begin(), ordered.end(), id) == ordered.end() && m_EntityMap.contains(id) &&
        GetEntityByUUID(id).GetComponent<RelationshipComponent>().Parent == 0)
      ordered.push_back(id);
  m_RootEntities = std::move(ordered);
}

void Scene::DeleteEntity(Entity entity) {
  CE_PROFILE_FUNCTION();
  if (m_IsRunning) {
    DeleteRuntimeEntity(entity);
  } else {
    // By UUID: the same entity can be queued twice, and the second run must find nothing.
    const UUID id = entity.GetUUID();
    m_SceneCommandQueue.push_back([this, id]() {
      DeleteEditTimeEntity(GetEntityByUUID(id));
    });
  }

  auto assetManager = Project::GetActive()->GetEditorAssetManager();
  MarkDirty();
}

void Scene::DuplicateEntity(Entity entity) { CE_PROFILE_FUNCTION(); PasteEntity(entity); }

Entity Scene::PasteEntity(Entity entity) {
  CE_PROFILE_FUNCTION();

  Entity newEntity = CreateEntity(entity.GetName() + "(Copy)");
  CopyComponentIfExists(AllComponents{}, newEntity, entity);
  return newEntity;
}

Entity Scene::FindEntityByName(const std::string_view &name) {
  CE_PROFILE_FUNCTION();
  auto view = m_Registry.view<NameComponent>();
  for (auto entity : view) {
    const NameComponent &nameComponent = view.get<NameComponent>(entity);
    if (nameComponent.Name == name) {
      return Entity{entity, this};
    }
  }
  return {};
}

Entity Scene::GetEntityByUUID(UUID entityID) {
  CE_PROFILE_FUNCTION();
  if (m_EntityMap.find(entityID) != m_EntityMap.end())
    return {m_EntityMap.at(entityID), this};
  return {};
}

Entity Scene::GetPrimaryCameraEntity() {
  CE_PROFILE_FUNCTION();

  auto view = m_Registry.view<CameraComponent>();
  for (auto entity : view) {
    const auto &cameraComponent = view.get<CameraComponent>(entity);
    if (cameraComponent.Primary && cameraComponent.Active)
      return Entity{entity, this};
  }
  return {};
}

Entity Scene::CreateEntity(const std::string &name, UUID parent) {
  CE_PROFILE_FUNCTION();
  return CreateEntityWithUUID(UUID(), name, parent);
}

Entity Scene::CreateEntityWithUUID(UUID uuid, const std::string &name, UUID parent) {
  CE_PROFILE_FUNCTION();
  Entity entity = {m_Registry.create(), this};

  entity.AddComponent<IDComponent>(uuid);
  auto &tag = entity.AddComponent<TagComponent>();
  tag.Tag = "None";
  auto &layer = entity.AddComponent<LayerComponent>();
  layer.Layer = "Default";
  auto &entityName = entity.AddComponent<NameComponent>();
  entityName.Name = name.empty() ? "GameObject" : name;
  auto &relationship = entity.AddComponent<RelationshipComponent>();
  auto &osc = entity.AddComponent<ObjectStateComponent>();
  if (parent.uuid() != 0) { // Child
    relationship.Parent = parent;
    UUID rootParentID = relationship.Parent;
    Entity rootParent = GetEntityByUUID(rootParentID);
    while (rootParentID != 0) {
      rootParent = GetEntityByUUID(rootParentID);
      auto &prc = rootParent.GetComponent<RelationshipComponent>();
      rootParentID = prc.Parent;
    }

    if (rootParent.HasComponent<PrefabLinkComponent>()) {
      osc.PrefabAdded = true;
    }

    // Created under a locked parent: locked with it.
    if (Entity p = GetEntityByUUID(parent); p && p.HasComponent<ObjectStateComponent>()) {
      osc.HierarchyLocked = p.GetComponent<ObjectStateComponent>().Locked;
      osc.Locked = osc.SelfLocked || osc.HierarchyLocked;
    }
  } else {
    m_RootEntities.push_back(uuid);
  }

  entity.AddComponent<TransformComponent>();

  m_EntityMap[uuid] = entity.GetEntityID();

  auto assetManager = Project::GetActive()->GetEditorAssetManager();
  MarkDirty();

  return entity;
}

// Locked = locked itself OR under a locked ancestor. (It used to be SelfLocked && HierarchyLocked,
// the rule for Active copied over; HierarchyLocked starts false, so nothing could ever lock.)
void Scene::SetEntityLocked(Entity entity, bool locked) {
  CE_PROFILE_FUNCTION();
  auto &state = entity.GetComponent<ObjectStateComponent>();
  state.SelfLocked = locked;

  bool parentLocked = false;
  if (Entity parent = GetEntityByUUID(entity.GetComponent<RelationshipComponent>().Parent))
    parentLocked = parent.GetComponent<ObjectStateComponent>().Locked;

  SetEntityChildLockedRecursive(entity, parentLocked);
}

void Scene::SetEntityChildLockedRecursive(Entity entity, bool parentLocked) {
  CE_PROFILE_FUNCTION();
  auto &state = entity.GetComponent<ObjectStateComponent>();
  state.HierarchyLocked = parentLocked;
  state.Locked = state.SelfLocked || state.HierarchyLocked; // the old code never set this on children
  const bool effectiveLocked = state.Locked;

  // Copied: nothing here adds components, but recursion shouldn't hold a reference anyway.
  const std::vector<UUID> children = entity.GetComponent<RelationshipComponent>().Children;
  for (UUID childUUID : children) {
    Entity c = GetEntityByUUID(childUUID);
    if (c) {
      SetEntityChildLockedRecursive(c, effectiveLocked);
    }
  }
}

// What turning an object on or off does while playing: its physics, and its scripts' OnStart
// when it comes on (OnStartEntity skips an object that's off). Nothing while editing. (These
// returned early while editing once, which left the change from reaching the object's children:
// below anything with a script or physics, children kept their old state.)
void Scene::ApplyActiveState(Entity entity, bool active) {
  if (!m_IsRunning)
    return;
  if (entity.HasComponent<Rigidbody2DComponent>() || entity.HasComponent<Rigidbody3DComponent>())
    Physics::Get().EnableRigidbody(entity, active);
  if (entity.HasComponent<BoxCollider2DComponent>() || entity.HasComponent<CircleCollider2DComponent>())
    Physics::Get().EnableCollider(entity, active);
  if (entity.HasComponent<ScriptComponentContainer>())
    ScriptEngine::GetMutable().OnStartEntity(entity);
}

void Scene::SetEntityActive(Entity entity, bool active) {
  CE_PROFILE_FUNCTION();
  m_SceneCommandQueue.push_back([this, entity, active]() {
    auto &state = entity.GetComponent<ObjectStateComponent>();
    state.SelfActive = active;

    // Evaluate against parent hierarchy
    bool parentActive = true;
    auto &rel = entity.GetComponent<RelationshipComponent>();
    if (rel.Parent != 0) {
      Entity parent = GetEntityByUUID(rel.Parent);
      if (parent) {
        parentActive = parent.GetComponent<ObjectStateComponent>().HierarchyActive
          && parent.GetComponent<ObjectStateComponent>().Active;
      }
    }

    state.HierarchyActive = parentActive;
    state.Active = state.SelfActive && state.HierarchyActive;
    ApplyActiveState(entity, state.Active);

    // Propagate down to all children immediately
    for (UUID childUUID : rel.Children) {
      Entity child = GetEntityByUUID(childUUID);
      if (child) {
        SetEntityChildActiveRecursive(child, state.Active);
      }
    }
  });

  auto assetManager = Project::GetActive()->GetEditorAssetManager();
  MarkDirty();
}

void Scene::SetEntityChildActiveRecursive(Entity entity, bool parentActive) {
  CE_PROFILE_FUNCTION();
  auto &state = entity.GetComponent<ObjectStateComponent>();
  state.HierarchyActive = parentActive;
  bool effectiveActive = state.SelfActive && state.HierarchyActive;
  // (a child turned on while its parent was off comes on with the parent)
  state.Active = effectiveActive;
  ApplyActiveState(entity, effectiveActive);

  auto &rel = entity.GetComponent<RelationshipComponent>();
  for (UUID childUUID : rel.Children) {
    Entity c = GetEntityByUUID(childUUID);
    if (c) {
      SetEntityChildActiveRecursive(c, effectiveActive);
    }
  }
}

// ---------------------------------------------------------------------------
// Prefabs
// ---------------------------------------------------------------------------

Entity Scene::InstantiatePrefab(const UUID &prefabID, const UUID &parentID) {
  CE_PROFILE_FUNCTION();

  // 1. Fetch the Prefab asset via AssetManager using its UUID/handle
  Ref<Prefab> prefab = AssetManager::GetAsset<Prefab>(prefabID);
  if (!prefab) {
    CE_API_WARN("Failed to load prefab with asset handle: {0}", (uint64_t)prefabID);
    if (auto consolePanel = PanelManager::FindPanel<ConsolePanel>("ConsolePanel"))
      consolePanel->WriteWarning("Failed to load prefab with asset handle: " + std::to_string(prefabID));
    return {};
  }

  Asset::MetaData metaData = Project::GetActive()->GetEditorAssetManager()->GetMetaData(prefabID);

  Ref<Scene> prefabScene = prefab->GetScene();

  // 2. Validate prefab root entities
  const auto &prefabRoots = prefabScene->GetRootEntities();
  if (prefabRoots.empty()) {
    CE_API_WARN("Prefab {} has no root entity", (uint64_t)prefabID);
    if (auto consolePanel = PanelManager::FindPanel<ConsolePanel>("ConsolePanel"))
      consolePanel->WriteWarning("Prefab: " + std::to_string(prefabID) + " has no root entity!");
    return {};
  }

  Entity prefabRootEntity = prefabScene->GetEntityByUUID(prefabRoots[0]);
  if (!prefabRootEntity)
    return {};

  UUID newUUID = UUID(); // Generate a fresh unique ID for this instance

  std::string name = prefabRootEntity.GetName() + " (Prefab)";
  Entity newEntity = CreateEntityWithUUID(newUUID, name, 0);
  newEntity.AddComponent<PrefabLinkComponent>(prefabID, prefabRootEntity.GetUUID(), metaData.Version);

  CopyComponentIfExists<
    TagComponent,
    LayerComponent,
    ObjectStateComponent,
    TransformComponent,
    CameraComponent,
    SpriteRendererComponent,
    CircleRendererComponent,
    MeshRendererComponent,
    DirectionalLightComponent,
    PointLightComponent, SpotLightComponent,
    Rigidbody2DComponent,
    BoxCollider2DComponent,
    CircleCollider2DComponent,
    Rigidbody3DComponent,
    BoxCollider3DComponent,
    SphereCollider3DComponent,
    CapsuleCollider3DComponent,
    MeshCollider3DComponent,
    ScriptComponentContainer,
    RectTransformComponent,
    ButtonVisualComponent,
    PanelComponent,
    TextComponent,
    SliderComponent,
    DropdownComponent,
    InputTextComponent,
    CanvasComponent,
    CanvasGroupComponent, GridLayoutComponent, AudioSourceComponent, AudioListenerComponent, AnimatorComponent, NetworkObjectComponent, AvatarComponent, XRRigComponent, XRGrabbableComponent, XRGrabAnchorComponent, XRLocomotionComponent, XRUIPointerComponent, XRHandModelComponent, XRAvatarComponent,
    SelectableComponent
    >(newEntity, prefabRootEntity, false);
  // Its scripts' field values (the component holds only which scripts: the values are kept by
  // the script engine, per object). Without them every script started at its defaults.
  if (prefabRootEntity.HasComponent<ScriptComponentContainer>())
    ScriptEngine::GetMutable().CopyScriptFields(prefabRootEntity, newEntity, /*keepEdits*/ false);

  std::vector<UUID> created{newUUID}; // (every entity this makes, for their scripts below)

  // Recursive lambda to clone the prefab hierarchy
  std::function<void(Entity, UUID)> cloneEntityRecursive =
    [&](Entity srcEntity, UUID currentParentUUID) {
      UUID cloneUUID = UUID(); // fresh ID for this instantiation

      Entity cloned = CreateEntityWithUUID(cloneUUID, srcEntity.GetName(), currentParentUUID);
      created.push_back(cloneUUID);

      CopyComponentIfExists<
        TagComponent,
        LayerComponent,
        ObjectStateComponent,
        TransformComponent,
        CameraComponent,
        SpriteRendererComponent,
        CircleRendererComponent,
        MeshRendererComponent,
        DirectionalLightComponent,
        PointLightComponent, SpotLightComponent,
        Rigidbody2DComponent,
        BoxCollider2DComponent,
        CircleCollider2DComponent,
        Rigidbody3DComponent,
        BoxCollider3DComponent,
        SphereCollider3DComponent,
        CapsuleCollider3DComponent,
        MeshCollider3DComponent,
        ScriptComponentContainer,
        PrefabLinkComponent,
        RectTransformComponent,
        ButtonVisualComponent,
        PanelComponent,
        TextComponent,
        SliderComponent,
        DropdownComponent,
        InputTextComponent,
        CanvasComponent,
        CanvasGroupComponent, GridLayoutComponent, AudioSourceComponent, AudioListenerComponent, AnimatorComponent, NetworkObjectComponent, AvatarComponent, XRRigComponent, XRGrabbableComponent, XRGrabAnchorComponent, XRLocomotionComponent, XRUIPointerComponent, XRHandModelComponent, XRAvatarComponent,
        SelectableComponent
        >(cloned, srcEntity, false);
      if (srcEntity.HasComponent<ScriptComponentContainer>())
        ScriptEngine::GetMutable().CopyScriptFields(srcEntity, cloned, /*keepEdits*/ false);

      auto &srcRc = srcEntity.GetComponent<RelationshipComponent>();
      for (UUID childOldUUID : srcRc.Children) {
        Entity childSrc = prefabScene->GetEntityByUUID(childOldUUID);
        if (childSrc) {
          cloneEntityRecursive(childSrc, cloneUUID);
        }
      }
    };

  auto &rc = prefabRootEntity.GetComponent<RelationshipComponent>();
  for (UUID childOldUUID : rc.Children) {
    Entity childSrc = prefabScene->GetEntityByUUID(childOldUUID);
    if (childSrc) {
      cloneEntityRecursive(childSrc, newUUID);
    }
  }

  // 4. If a valid parentID was provided, explicitly push the newly created root
  // into the parent's Children list
  if (parentID != 0) {
    Entity parentEntity = GetEntityByUUID(parentID);
    if (parentEntity && newEntity) {
      parentEntity.GetComponent<RelationshipComponent>().Children.push_back(newEntity.GetUUID());
    }
  }

  RegisterParents();
  // Event targets inside the prefab pointed at the prefab's own entities; point them at this copy.
  std::unordered_map<UUID, UUID> remap;
  UIEvents::BuildHierarchyMap(prefabRootEntity, newEntity, remap);
  UIEvents::RemapTargets(newEntity, remap);

  // Made while playing: its scripts come to life now (all made and given their fields first, so
  // one's OnStart can find another's), as the scene's own do when play starts.
  if (m_IsRunning) {
    ScriptEngine &scripts = ScriptEngine::GetMutable();
    std::vector<Entity> withScripts;
    for (UUID id : created)
      if (Entity e = GetEntityByUUID(id); e && e.HasComponent<ScriptComponentContainer>())
        withScripts.push_back(e);
    for (Entity e : withScripts)
      scripts.LoadEntityScriptInstances(e);
    for (Entity e : withScripts)
      scripts.LoadEnityFieldInstances(e);
    for (Entity e : withScripts)
      if (e.GetComponent<ObjectStateComponent>().SelfActive && e.GetComponent<ObjectStateComponent>().HierarchyActive)
        scripts.OnStartEntity(e);
  }

  return newEntity;
}

// The meshes and lights of the active entities (parents' transforms applied), drawn lit before
// the 2D pass. Nothing at all happens in a scene without meshes.
void Scene::Render3D(const glm::mat4 &viewProjection, const glm::vec3 &cameraPosition) {
  CE_PROFILE_FUNCTION();
  {
    auto meshes = m_Registry.view<MeshRendererComponent>();
    auto hands = m_Registry.view<XRHandModelComponent>();
    if (meshes.begin() == meshes.end() && (hands.begin() == hands.end() || !m_IsRunning))
      return;
  }

  struct Item {
    glm::mat4 World;
    Entity E;
  };
  std::vector<Item> items;
  std::vector<std::pair<XR::DrawPiece, int>> pieces; // (hand models' palms and fingers, with their object's id)
  std::vector<XR::DrawPiece> handPieces;
  LightEnvironment lights;
  bool anyLight = false, directional = false;
  std::function<void(Entity, const glm::mat4 &)> visit = [&](Entity e, const glm::mat4 &parent) {
    if (!e || !e.GetComponent<ObjectStateComponent>().Active)
      return;
    const glm::mat4 world = parent * e.GetComponent<TransformComponent>().GetLocalTransform();
    if (e.HasComponent<MeshRendererComponent>()) {
      const auto &mrc = e.GetComponent<MeshRendererComponent>();
      if (mrc.Active && !mrc.Culled && IsOnRenderMask(e))
        items.push_back({world, e});
    }
    if (m_IsRunning && e.HasComponent<XRHandModelComponent>() && IsOnRenderMask(e)) {
      handPieces.clear();
      XR::GetHandModelPieces(e, handPieces);
      for (const XR::DrawPiece &piece : handPieces)
        pieces.push_back({piece, (int)e.GetEntityID()});
    }
    if (e.HasComponent<DirectionalLightComponent>()) {
      const auto &light = e.GetComponent<DirectionalLightComponent>();
      if (light.Active && !directional) { // the first one
        directional = anyLight = true;
        lights.Directional = DirectionalLight{glm::mat3(world) * glm::vec3(0.0f, 0.0f, -1.0f), light.Color, light.Intensity,
                                              light.CastShadows, light.ShadowStrength};
        lights.Ambient = light.AmbientColor;
      }
    }
    if (e.HasComponent<PointLightComponent>()) {
      const auto &light = e.GetComponent<PointLightComponent>();
      if (light.Active && lights.PointLights.size() < LightEnvironment::kMaxPointLights) {
        anyLight = true;
        lights.PointLights.push_back({glm::vec3(world[3]), light.Color, light.Intensity, light.Range});
      }
    }
    if (e.HasComponent<SpotLightComponent>()) {
      const auto &light = e.GetComponent<SpotLightComponent>();
      if (light.Active && lights.PointLights.size() < LightEnvironment::kMaxPointLights) {
        anyLight = true;
        PointLight spot{glm::vec3(world[3]), light.Color, light.Intensity, light.Range};
        spot.Spot = true;
        spot.Direction = glm::mat3(world) * glm::vec3(0.0f, 0.0f, -1.0f); // (its forward, as a directional light's)
        spot.InnerAngle = light.InnerAngle;
        spot.OuterAngle = light.OuterAngle;
        lights.PointLights.push_back(spot);
      }
    }
    for (UUID child : e.GetComponent<RelationshipComponent>().Children)
      visit(GetEntityByUUID(child), world);
  };
  for (UUID root : GetRootEntities())
    visit(GetEntityByUUID(root), glm::mat4(1.0f));
  if (items.empty() && pieces.empty())
    return;
  if (!anyLight)
    lights = LightEnvironment::Default(); // a scene without lights is still visible

  if (Project::GetActive()) {
    const GraphicsSettings &graphics = Project::GetConfig().Graphics;
    Renderer3D::SetShadowDistance(graphics.ShadowDistance);
    Renderer3D::SetShadowResolution(graphics.ShadowResolution);
    Renderer3D::SetShadowSoftness(graphics.ShadowSoftness);
  }
  Renderer3D::BeginScene(viewProjection, cameraPosition, lights);
  for (Item &item : items) {
    const auto &mrc = item.E.GetComponent<MeshRendererComponent>();
    Ref<Mesh> mesh = MeshLibrary::Get(mrc.Mesh);
    if (!mesh)
      continue;
    std::vector<Ref<Material>> materials;
    for (AssetHandle handle : mrc.Materials)
      materials.push_back(handle && AssetManager::IsAssetHandleValid(handle) &&
                                  AssetManager::GetAssetType(handle) == AssetType::Material
                              ? AssetManager::GetAsset<Material>(handle)
                              : nullptr);
    Renderer3D::DrawMesh(item.World, mesh, materials, (int)item.E.GetEntityID(), mrc.Lod, mrc.CastShadows);
  }
  for (const auto &[piece, id] : pieces)
    if (Ref<Mesh> mesh = MeshLibrary::Get(piece.Mesh))
      Renderer3D::DrawMesh(piece.World, mesh, {AssetManager::GetAsset<Material>(piece.Material)}, id);
  Renderer3D::EndScene();
}

bool Scene::IsOnRenderMask(Entity entity) const {
  return !entity.HasComponent<LayerComponent>() || (entity.GetComponent<LayerComponent>().RenderLayers & m_RenderMask) != 0;
}

void Scene::DrawEntityRecursive(Entity entity, const glm::mat4 &parentWorldMatrix) {
  CE_PROFILE_FUNCTION();
  auto &stateComponent = entity.GetComponent<ObjectStateComponent>();

  if (!stateComponent.Active) {
    return;
  }

  auto &tc = entity.GetComponent<TransformComponent>();
  auto &rc = entity.GetComponent<RelationshipComponent>();

  // 1. Compute true world matrix by multiplying parent's matrix with local matrix
  glm::mat4 worldMatrix = parentWorldMatrix * tc.GetLocalTransform();

  // 2. Update cached world components for physics and other systems
  Math::DecomposeTransform(worldMatrix, tc.WorldPosition, tc.WorldRotation, tc.WorldScale);

  // 3. Render Sprites (if this camera draws its render layers; its children are still visited)
  const bool drawn = IsOnRenderMask(entity);
  if (drawn && entity.HasComponent<SpriteRendererComponent>()) {
    auto &sprite = entity.GetComponent<SpriteRendererComponent>();
    Renderer2D::DrawSprite(worldMatrix, sprite, (int)entity.GetEntityID());
  }

  // 4. Render Circles
  if (drawn && entity.HasComponent<CircleRendererComponent>()) {
    auto &circle = entity.GetComponent<CircleRendererComponent>();
    Renderer2D::DrawCircle(worldMatrix, circle, (int)entity.GetEntityID());
  }

  // 5. Recursively draw all children, passing this entity's world matrix down
  for (auto childUUID : rc.Children) {
    Entity child = GetEntityByUUID(childUUID);
    if (child) {
      DrawEntityRecursive(child, worldMatrix);
    }
  }
}

void Scene::ReparentEntity(Entity entity, Entity newParent) {
  CE_PROFILE_FUNCTION();
  auto &rc = entity.GetComponent<RelationshipComponent>();
  auto &tc = entity.GetComponent<TransformComponent>();

  glm::mat4 oldWorldTransform = entity.GetWorldTransform();

  if (newParent && entity.IsChild(newParent.GetUUID())) {
    return;
  }

  // 1. Detach from old parent or root list
  if (rc.Parent != 0) {
    Entity oldParent = GetEntityByUUID(rc.Parent);
    auto &oldChildren = oldParent.GetComponent<RelationshipComponent>().Children;
    oldChildren.erase(std::remove(oldChildren.begin(), oldChildren.end(), entity.GetUUID()),
                      oldChildren.end());
  } else {
    m_RootEntities.erase(std::remove(m_RootEntities.begin(), m_RootEntities.end(), entity.GetUUID()),
                         m_RootEntities.end());
  }

  // 2. Attach to new parent
  if (newParent) {
    rc.Parent = newParent.GetUUID();
    auto &newParentRc = newParent.GetComponent<RelationshipComponent>();
    newParentRc.Children.push_back(entity.GetUUID());

    // Local = Inverse(NewParentWorld) * OldWorld
    glm::mat4 newParentWorldMatrix = newParent.GetWorldTransform();
    glm::mat4 localMatrix = glm::inverse(newParentWorldMatrix) * oldWorldTransform;

    glm::vec3 localRotation;
    Math::DecomposeTransform(localMatrix, tc.LocalPosition, localRotation, tc.LocalScale);
    tc.LocalRotation = localRotation;
  } else {
    // Unparenting to root: local transform IS the world transform
    rc.Parent = 0;

    glm::vec3 localRotation;
    Math::DecomposeTransform(oldWorldTransform, tc.LocalPosition, localRotation, tc.LocalScale);
    tc.LocalRotation = localRotation;

    m_RootEntities.push_back(entity.GetUUID());
  }
}

void Scene::MoveEntityBefore(Entity entityToMove, Entity targetEntity) {
  CE_PROFILE_FUNCTION();
  auto &moveRel = entityToMove.GetComponent<RelationshipComponent>();
  auto &targetRel = targetEntity.GetComponent<RelationshipComponent>();

  // Unlink from current parent/root
  if (moveRel.Parent != 0) {
    Entity oldParent = GetEntityByUUID(moveRel.Parent);
    auto &oldChildren = oldParent.GetComponent<RelationshipComponent>().Children;
    oldChildren.erase(std::remove(oldChildren.begin(), oldChildren.end(), entityToMove.GetUUID()),
                      oldChildren.end());
  } else {
    m_RootEntities.erase(std::remove(m_RootEntities.begin(), m_RootEntities.end(), entityToMove.GetUUID()),
                         m_RootEntities.end());
  }

  // Match target's parent
  moveRel.Parent = targetRel.Parent;

  if (targetRel.Parent != 0) {
    Entity parent = GetEntityByUUID(targetRel.Parent);
    auto &siblings = parent.GetComponent<RelationshipComponent>().Children;
    auto it = std::find(siblings.begin(), siblings.end(), targetEntity.GetUUID());
    siblings.insert(it, entityToMove.GetUUID());
  } else {
    auto it = std::find(m_RootEntities.begin(), m_RootEntities.end(), targetEntity.GetUUID());
    m_RootEntities.insert(it, entityToMove.GetUUID());
  }
}

void Scene::MoveEntityAfter(Entity entityToMove, Entity targetEntity) {
  CE_PROFILE_FUNCTION();
  auto &moveRel = entityToMove.GetComponent<RelationshipComponent>();
  auto &targetRel = targetEntity.GetComponent<RelationshipComponent>();

  // Unlink from current parent/root
  if (moveRel.Parent != 0) {
    Entity oldParent = GetEntityByUUID(moveRel.Parent);
    auto &oldChildren = oldParent.GetComponent<RelationshipComponent>().Children;
    oldChildren.erase(std::remove(oldChildren.begin(), oldChildren.end(), entityToMove.GetUUID()),
                      oldChildren.end());
  } else {
    m_RootEntities.erase(std::remove(m_RootEntities.begin(), m_RootEntities.end(), entityToMove.GetUUID()),
                         m_RootEntities.end());
  }

  // Match target's parent
  moveRel.Parent = targetRel.Parent;

  if (targetRel.Parent != 0) {
    Entity parent = GetEntityByUUID(targetRel.Parent);
    auto &siblings = parent.GetComponent<RelationshipComponent>().Children;
    auto it = std::find(siblings.begin(), siblings.end(), targetEntity.GetUUID());
    if (it != siblings.end()) {
      siblings.insert(it + 1, entityToMove.GetUUID());
    }
  } else {
    auto it = std::find(m_RootEntities.begin(), m_RootEntities.end(), targetEntity.GetUUID());
    if (it != m_RootEntities.end()) {
      m_RootEntities.insert(it + 1, entityToMove.GetUUID());
    }
  }
}

void Scene::RefreshActiveStates() {
  CE_PROFILE_FUNCTION();
  std::function<void(Entity, bool)> apply = [&](Entity e, bool parentActive) {
    auto &state = e.GetComponent<ObjectStateComponent>();
    state.HierarchyActive = parentActive;
    state.Active = state.SelfActive && parentActive;
    for (UUID child : e.GetComponent<RelationshipComponent>().Children)
      if (Entity c = GetEntityByUUID(child))
        apply(c, state.Active);
  };
  auto view = m_Registry.view<RelationshipComponent, ObjectStateComponent>();
  for (auto id : view) {
    const UUID parent = view.get<RelationshipComponent>(id).Parent;
    if (parent == 0 || !GetEntityByUUID(parent)) // (the tops of the hierarchy)
      apply(Entity{id, this}, true);
  }
}

void Scene::RegisterParents() {
  CE_PROFILE_FUNCTION();
  auto view = m_Registry.view<IDComponent, RelationshipComponent>();

  // 1) Clear stale child lists first so no parent is wiped mid-build
  for (auto entity : view) {
    view.get<RelationshipComponent>(entity).Children.clear();
  }

  // 2) Gather and reverse to preserve forward creation order
  std::vector<entt::entity> orderedEntities(view.begin(), view.end());
  std::reverse(orderedEntities.begin(), orderedEntities.end());

  // 3) Re-link children to parents
  for (auto entity : orderedEntities) {
    auto [id, relation] = view.get<IDComponent, RelationshipComponent>(entity);
    if (relation.Parent != 0) {
      if (Entity parent = GetEntityByUUID(relation.Parent)) {
        parent.GetComponent<RelationshipComponent>().Children.push_back(id.ID);
      }
    }
  }
}

void Scene::SyncEntityComponentsFromPrefab(Entity dstEntity, Entity srcPrefabEntity, bool preserveInstanceTransform, bool forceUpdate) {
  CE_PROFILE_FUNCTION();
  TransformComponent savedTransform;
  bool savedSelfActive = true;
  if (dstEntity.HasComponent<TransformComponent>()) {
    savedTransform = dstEntity.GetComponent<TransformComponent>();
  }
  // The instance root's RectTransform is its placement, like its Transform: never overridden
  // by the prefab (and never marked as an override, see PrefabManager::TracksOverride).
  std::optional<RectTransformComponent> savedRootRect;
  if (dstEntity.HasComponent<PrefabLinkComponent>() && dstEntity.HasComponent<RectTransformComponent>())
    savedRootRect = dstEntity.GetComponent<RectTransformComponent>();
  if (dstEntity.HasComponent<ObjectStateComponent>()) {
    savedSelfActive = dstEntity.GetComponent<ObjectStateComponent>().SelfActive;
  }

  // Copy/overwrite components present on the prefab entity (preserving IDComponent and RelationshipComponent)
  if (!forceUpdate) {
    CopyComponentIfExistsAndNotDirty<
      TagComponent,
      LayerComponent,
      ObjectStateComponent,
      TransformComponent,
      CameraComponent,
      SpriteRendererComponent,
      CircleRendererComponent,
      MeshRendererComponent,
      DirectionalLightComponent,
      PointLightComponent, SpotLightComponent,
      Rigidbody2DComponent,
      BoxCollider2DComponent,
      CircleCollider2DComponent,
      Rigidbody3DComponent,
      BoxCollider3DComponent,
      SphereCollider3DComponent,
      CapsuleCollider3DComponent,
      MeshCollider3DComponent,
      ScriptComponentContainer,
      RectTransformComponent,
      ButtonVisualComponent,
      PanelComponent,
      TextComponent,
      SliderComponent,
      DropdownComponent,
      InputTextComponent,
      CanvasComponent,
      CanvasGroupComponent, GridLayoutComponent, AudioSourceComponent, AudioListenerComponent, AnimatorComponent, NetworkObjectComponent, AvatarComponent, XRRigComponent, XRGrabbableComponent, XRGrabAnchorComponent, XRLocomotionComponent, XRUIPointerComponent, XRHandModelComponent, XRAvatarComponent,
      SelectableComponent
      >(dstEntity, srcPrefabEntity);
  } else {
    CopyComponentIfExists<
      TagComponent,
      LayerComponent,
      ObjectStateComponent,
      TransformComponent,
      CameraComponent,
      SpriteRendererComponent,
      CircleRendererComponent,
      MeshRendererComponent,
      DirectionalLightComponent,
      PointLightComponent, SpotLightComponent,
      Rigidbody2DComponent,
      BoxCollider2DComponent,
      CircleCollider2DComponent,
      Rigidbody3DComponent,
      BoxCollider3DComponent,
      SphereCollider3DComponent,
      CapsuleCollider3DComponent,
      MeshCollider3DComponent,
      ScriptComponentContainer,
      RectTransformComponent,
      ButtonVisualComponent,
      PanelComponent,
      TextComponent,
      SliderComponent,
      DropdownComponent,
      InputTextComponent,
      CanvasComponent,
      CanvasGroupComponent, GridLayoutComponent, AudioSourceComponent, AudioListenerComponent, AnimatorComponent, NetworkObjectComponent, AvatarComponent, XRRigComponent, XRGrabbableComponent, XRGrabAnchorComponent, XRLocomotionComponent, XRUIPointerComponent, XRHandModelComponent, XRAvatarComponent,
      SelectableComponent
      >(dstEntity, srcPrefabEntity, forceUpdate);
  }

  if (preserveInstanceTransform && dstEntity.HasComponent<TransformComponent>()) {
    dstEntity.GetComponent<TransformComponent>() = savedTransform;
  }
  if (savedRootRect && dstEntity.HasComponent<RectTransformComponent>())
    dstEntity.GetComponent<RectTransformComponent>() = *savedRootRect;

  if (dstEntity.HasComponent<ObjectStateComponent>()) {
    dstEntity.GetComponent<ObjectStateComponent>().SelfActive = savedSelfActive;
  }

  if (dstEntity.HasComponent<ScriptComponentContainer>()) {
    ScriptEngine::GetMutable().CopyScriptFields(srcPrefabEntity, dstEntity);
  }

  // Remove components that exist on dstEntity but were removed from srcPrefabEntity
  auto removeIfMissingOnPrefab = [&]<typename T>() {
    if constexpr (!std::is_same_v<T, IDComponent> &&
                  !std::is_same_v<T, RelationshipComponent> &&
                  !std::is_same_v<T, PrefabLinkComponent>) {
      if (dstEntity.HasComponent<T>() && !srcPrefabEntity.HasComponent<T>()) {
        dstEntity.RemoveComponent<T>();
      }
    }
  };

  removeIfMissingOnPrefab.template operator()<TagComponent>();
  removeIfMissingOnPrefab.template operator()<LayerComponent>();
  removeIfMissingOnPrefab.template operator()<ObjectStateComponent>();
  removeIfMissingOnPrefab.template operator()<TransformComponent>();
  removeIfMissingOnPrefab.template operator()<CameraComponent>();
  removeIfMissingOnPrefab.template operator()<SpriteRendererComponent>();
  removeIfMissingOnPrefab.template operator()<CircleRendererComponent>();
  removeIfMissingOnPrefab.template operator()<MeshRendererComponent>();
  removeIfMissingOnPrefab.template operator()<DirectionalLightComponent>();
  removeIfMissingOnPrefab.template operator()<PointLightComponent>();
  removeIfMissingOnPrefab.template operator()<SpotLightComponent>();
  removeIfMissingOnPrefab.template operator()<Rigidbody2DComponent>();
  removeIfMissingOnPrefab.template operator()<BoxCollider2DComponent>();
  removeIfMissingOnPrefab.template operator()<CircleCollider2DComponent>();
  removeIfMissingOnPrefab.template operator()<Rigidbody3DComponent>();
  removeIfMissingOnPrefab.template operator()<BoxCollider3DComponent>();
  removeIfMissingOnPrefab.template operator()<SphereCollider3DComponent>();
  removeIfMissingOnPrefab.template operator()<CapsuleCollider3DComponent>();
  removeIfMissingOnPrefab.template operator()<MeshCollider3DComponent>();
  removeIfMissingOnPrefab.template operator()<ScriptComponentContainer>();
  removeIfMissingOnPrefab.template operator()<RectTransformComponent>();
  removeIfMissingOnPrefab.template operator()<ButtonVisualComponent>();
  removeIfMissingOnPrefab.template operator()<PanelComponent>();
  removeIfMissingOnPrefab.template operator()<TextComponent>();
  removeIfMissingOnPrefab.template operator()<SliderComponent>();
  removeIfMissingOnPrefab.template operator()<DropdownComponent>();
  removeIfMissingOnPrefab.template operator()<InputTextComponent>();
  removeIfMissingOnPrefab.template operator()<CanvasComponent>();
  removeIfMissingOnPrefab.template operator()<CanvasGroupComponent>();
  removeIfMissingOnPrefab.template operator()<GridLayoutComponent>();
  removeIfMissingOnPrefab.template operator()<AudioSourceComponent>();
  removeIfMissingOnPrefab.template operator()<AudioListenerComponent>();
  removeIfMissingOnPrefab.template operator()<AnimatorComponent>();
  removeIfMissingOnPrefab.template operator()<NetworkObjectComponent>();
  removeIfMissingOnPrefab.template operator()<AvatarComponent>();
  removeIfMissingOnPrefab.template operator()<XRRigComponent>();
  removeIfMissingOnPrefab.template operator()<XRGrabbableComponent>();
  removeIfMissingOnPrefab.template operator()<XRGrabAnchorComponent>();
  removeIfMissingOnPrefab.template operator()<XRLocomotionComponent>();
  removeIfMissingOnPrefab.template operator()<XRUIPointerComponent>();
  removeIfMissingOnPrefab.template operator()<XRHandModelComponent>();
  removeIfMissingOnPrefab.template operator()<XRAvatarComponent>();
  removeIfMissingOnPrefab.template operator()<SelectableComponent>();
}

void Scene::SyncPrefabHierarchyRecursive(Entity dstEntity, Entity srcPrefabEntity, AssetHandle prefabID, uint32_t prefabVersion, bool forceUpdate) {
  CE_PROFILE_FUNCTION();
  if (!dstEntity || !srcPrefabEntity)
    return;

  SyncEntityComponentsFromPrefab(dstEntity, srcPrefabEntity, true, forceUpdate);

  if (dstEntity.HasComponent<PrefabLinkComponent>()) {
    auto &link = dstEntity.GetComponent<PrefabLinkComponent>();
    link.PrefabID = prefabID;
    link.LastKnownVersion = prefabVersion;
  }

  // Copies, not references: creating a child below adds components to this registry, which can
  // reallocate RelationshipComponent storage and leave a held reference dangling.
  const std::vector<UUID> srcChildren = srcPrefabEntity.GetComponent<RelationshipComponent>().Children;
  std::vector<UUID> unmatchedExistingChildren = dstEntity.GetComponent<RelationshipComponent>().Children;

  // Match/create child entities in prefab child order while preserving existing child UUIDs/order where possible
  std::vector<UUID> updatedChildren;
  updatedChildren.reserve(srcChildren.size());

  for (UUID srcChildUUID : srcChildren) {
    Entity srcChild = srcPrefabEntity.GetScene()->GetEntityByUUID(srcChildUUID);
    if (!srcChild)
      continue;

    // By name (NameComponent). The Tag is "None" on nearly every entity, so matching on it paired
    // children arbitrarily and named new ones "None", which also broke name paths like a
    // slider's "Fill Area/Fill".
    const std::string srcChildName = srcChild.GetName();

    // Try matching an existing child by name first
    UUID matchedUUID = 0;
    for (auto it = unmatchedExistingChildren.begin(); it != unmatchedExistingChildren.end(); ++it) {
      Entity candidate = GetEntityByUUID(*it);
      if (candidate && candidate.GetName() == srcChildName) {
        matchedUUID = *it;
        unmatchedExistingChildren.erase(it);
        break;
      }
    }

    Entity dstChild;
    if (matchedUUID != 0) {
      dstChild = GetEntityByUUID(matchedUUID);
    } else {
      dstChild = CreateEntity(srcChildName, dstEntity.GetUUID());
    }

    if (dstChild) {
      dstChild.GetComponent<RelationshipComponent>().Parent = dstEntity.GetUUID();
      updatedChildren.push_back(dstChild.GetUUID());
      SyncPrefabHierarchyRecursive(dstChild, srcChild, prefabID, prefabVersion, forceUpdate);
    }
  }

  // Delete child entities that were removed from the prefab
  for (UUID leftoverChildUUID : unmatchedExistingChildren) {
    Entity leftoverChild = GetEntityByUUID(leftoverChildUUID);
    if (leftoverChild) {
      DeleteEntity(leftoverChild);
    }
  }

  dstEntity.GetComponent<RelationshipComponent>().Children = std::move(updatedChildren);
}

void Scene::RecursiveUpdatePrefabs(const UUID &entityID, bool forceUpdate) {
  CE_PROFILE_FUNCTION();
  Entity entity = GetEntityByUUID(entityID);
  if (!entity)
    return;

  // Snapshot children before potential structural changes
  std::vector<UUID> childSnapshot = entity.GetComponent<RelationshipComponent>().Children;

  bool updatedThisNode = false;
  if (entity.HasComponent<PrefabLinkComponent>()) {
    auto &link = entity.GetComponent<PrefabLinkComponent>();
    Asset::MetaData metaData = Project::GetActive()->GetEditorAssetManager()->GetMetaData(link.PrefabID);

    if (metaData.Version > link.LastKnownVersion || forceUpdate) {
      Ref<Prefab> prefab = AssetManager::GetAsset<Prefab>(link.PrefabID);
      Ref<Scene> prefabScene = prefab ? prefab->GetScene() : nullptr;
      if (prefabScene && !prefabScene->m_RootEntities.empty()) {
        UUID rootEntityID = prefabScene->m_RootEntities[0];
        Entity prefabRoot = prefabScene->GetEntityByUUID(rootEntityID);
        if (prefabRoot) {
          SyncPrefabHierarchyRecursive(entity, prefabRoot, link.PrefabID, metaData.Version, forceUpdate);
          // Components just copied from the prefab carry prefab-space event targets.
          std::unordered_map<UUID, UUID> remap;
          UIEvents::BuildHierarchyMap(prefabRoot, entity, remap);
          UIEvents::RemapTargets(entity, remap);
          updatedThisNode = true;
        }
      }
    }
  }

  // If this node wasn't just synced from its own prefab root, recurse into existing children
  if (!updatedThisNode) {
    for (const UUID &childID : childSnapshot) {
      RecursiveUpdatePrefabs(childID);
    }
  }
}

void Scene::UpdateAllPrefabs() {
  CE_PROFILE_FUNCTION();
  for (auto &entity : m_RootEntities) {
    RecursiveUpdatePrefabs(entity);
  }
}

void Scene::ExecuteSceneCommandQueue() {
  CE_PROFILE_FUNCTION();
  std::vector<std::function<void()>> copy;
  {
    std::scoped_lock<std::mutex> lock(m_SceneCommandQueueMutex);
    copy = m_SceneCommandQueue;
    m_SceneCommandQueue.clear();
  }

  for (auto &function : copy)
    function();
}

// On Component Added

template <typename T>
void Scene::OnComponentAdded(Entity entity, T &component) {
  CE_PROFILE_FUNCTION();
  static_assert(false, "Component Not Supported!");
}

template <>
void Scene::OnComponentAdded<LayerComponent>(Entity entity, LayerComponent &component) { CE_PROFILE_FUNCTION(); }

template <>
void Scene::OnComponentAdded<TagComponent>(Entity entity, TagComponent &component) { CE_PROFILE_FUNCTION(); }

template <>
void Scene::OnComponentAdded<ObjectStateComponent>(Entity entity, ObjectStateComponent &component) { CE_PROFILE_FUNCTION(); }

template <>
void Scene::OnComponentAdded<CameraComponent>(Entity entity, CameraComponent &component) {
  CE_PROFILE_FUNCTION();
  if (m_ViewportWidth > 0 && m_ViewportHeight > 0)
    component.ApplyView(component.Resolve(m_ViewportWidth, m_ViewportHeight));
}

template <>
void Scene::OnComponentAdded<TransformComponent>(Entity entity, TransformComponent &component) { CE_PROFILE_FUNCTION(); }

template <>
void Scene::OnComponentAdded<CircleRendererComponent>(Entity entity, CircleRendererComponent &component) { CE_PROFILE_FUNCTION(); }

template <>
void Scene::OnComponentAdded<MeshRendererComponent>(Entity entity, MeshRendererComponent &component) { CE_PROFILE_FUNCTION(); }

template <>
void Scene::OnComponentAdded<DirectionalLightComponent>(Entity entity, DirectionalLightComponent &component) { CE_PROFILE_FUNCTION(); }

template <>
void Scene::OnComponentAdded<PointLightComponent>(Entity entity, PointLightComponent &component) { CE_PROFILE_FUNCTION(); }

template <>
void Scene::OnComponentAdded<SpotLightComponent>(Entity entity, SpotLightComponent &component) { CE_PROFILE_FUNCTION(); }

template <>
void Scene::OnComponentAdded<SpriteRendererComponent>(Entity entity, SpriteRendererComponent &component) { CE_PROFILE_FUNCTION(); }

template <>
void Scene::OnComponentAdded<Rigidbody3DComponent>(Entity entity, Rigidbody3DComponent &component) {
  CE_PROFILE_FUNCTION();
  if (m_IsRunning)
    Physics::Get().EnableRigidbody(entity, true);
}

template <>
void Scene::OnComponentAdded<BoxCollider3DComponent>(Entity entity, BoxCollider3DComponent &component) {
  CE_PROFILE_FUNCTION();
  if (m_IsRunning)
    Physics::Get().EnableCollider(entity, true);
}

template <>
void Scene::OnComponentAdded<SphereCollider3DComponent>(Entity entity, SphereCollider3DComponent &component) {
  CE_PROFILE_FUNCTION();
  if (m_IsRunning)
    Physics::Get().EnableCollider(entity, true);
}

template <>
void Scene::OnComponentAdded<CapsuleCollider3DComponent>(Entity entity, CapsuleCollider3DComponent &component) {
  CE_PROFILE_FUNCTION();
  if (m_IsRunning)
    Physics::Get().EnableCollider(entity, true);
}

template <>
void Scene::OnComponentAdded<MeshCollider3DComponent>(Entity entity, MeshCollider3DComponent &component) {
  CE_PROFILE_FUNCTION();
  if (m_IsRunning)
    Physics::Get().EnableCollider(entity, true);
}

template <>
void Scene::OnComponentAdded<Rigidbody2DComponent>(Entity entity, Rigidbody2DComponent &component) {
  CE_PROFILE_FUNCTION();
  if (!m_IsRunning)
    return;

  Physics::Get().EnableRigidbody(entity, true);
}

template <>
void Scene::OnComponentAdded<NameComponent>(Entity entity, NameComponent &component) { CE_PROFILE_FUNCTION(); }

template <>
void Scene::OnComponentAdded<BoxCollider2DComponent>(Entity entity, BoxCollider2DComponent &component) {
  CE_PROFILE_FUNCTION();
  if (!m_IsRunning)
    return;

  Physics::Get().EnableCollider(entity, true);
}

template <>
void Scene::OnComponentAdded<CircleCollider2DComponent>(Entity entity, CircleCollider2DComponent &component) {
  CE_PROFILE_FUNCTION();
  if (!m_IsRunning)
    return;

  Physics::Get().EnableCollider(entity, true);
}

template <>
void Scene::OnComponentAdded<ScriptComponentContainer>(Entity entity, ScriptComponentContainer &component) {
  CE_PROFILE_FUNCTION();
  for (auto &sc : component.Scripts)
    sc.Loaded = false;

  if (!m_IsRunning)
    return;

  ScriptEngine::GetMutable().OnStartEntity(entity);
}

template <>
void Scene::OnComponentAdded<PrefabLinkComponent>(Entity entity, PrefabLinkComponent &component) { CE_PROFILE_FUNCTION(); }

template <>
void Scene::OnComponentAdded<IDComponent>(Entity entity, IDComponent &component) { CE_PROFILE_FUNCTION(); }

template <>
void Scene::OnComponentAdded<RelationshipComponent>(Entity entity, RelationshipComponent &component) { CE_PROFILE_FUNCTION(); }

template <>
void Scene::OnComponentAdded<RectTransformComponent>(Entity entity, RectTransformComponent &component) { CE_PROFILE_FUNCTION(); }

template <>
void Scene::OnComponentAdded<ButtonVisualComponent>(Entity entity, ButtonVisualComponent &component) { CE_PROFILE_FUNCTION(); }

template <>
void Scene::OnComponentAdded<PanelComponent>(Entity entity, PanelComponent &component) { CE_PROFILE_FUNCTION(); }

template <>
void Scene::OnComponentAdded<TextComponent>(Entity entity, TextComponent &component) { CE_PROFILE_FUNCTION(); }

template <>
void Scene::OnComponentAdded<SliderComponent>(Entity entity, SliderComponent &component) { CE_PROFILE_FUNCTION(); }

template <>
void Scene::OnComponentAdded<DropdownComponent>(Entity entity, DropdownComponent &component) { CE_PROFILE_FUNCTION(); }
template <>
void Scene::OnComponentAdded<InputTextComponent>(Entity entity, InputTextComponent &component) { CE_PROFILE_FUNCTION(); }

template <>
void Scene::OnComponentAdded<CanvasComponent>(Entity entity, CanvasComponent &component) { CE_PROFILE_FUNCTION(); }

template <>
void Scene::OnComponentAdded<CanvasGroupComponent>(Entity entity, CanvasGroupComponent &component) { CE_PROFILE_FUNCTION(); }
template <>
void Scene::OnComponentAdded<GridLayoutComponent>(Entity entity, GridLayoutComponent &component) { CE_PROFILE_FUNCTION(); }
template <>
void Scene::OnComponentAdded<AudioSourceComponent>(Entity entity, AudioSourceComponent &component) { CE_PROFILE_FUNCTION(); }
template <>
void Scene::OnComponentAdded<AudioListenerComponent>(Entity entity, AudioListenerComponent &component) { CE_PROFILE_FUNCTION(); }
template <>
void Scene::OnComponentAdded<AnimatorComponent>(Entity entity, AnimatorComponent &component) { CE_PROFILE_FUNCTION(); }
template <>
void Scene::OnComponentAdded<NetworkObjectComponent>(Entity entity, NetworkObjectComponent &component) { CE_PROFILE_FUNCTION(); }
template <>
void Scene::OnComponentAdded<AvatarComponent>(Entity entity, AvatarComponent &component) { CE_PROFILE_FUNCTION(); }
template <>
void Scene::OnComponentAdded<XRRigComponent>(Entity entity, XRRigComponent &component) { CE_PROFILE_FUNCTION(); }
template <>
void Scene::OnComponentAdded<XRGrabbableComponent>(Entity entity, XRGrabbableComponent &component) { CE_PROFILE_FUNCTION(); }
template <>
void Scene::OnComponentAdded<XRGrabAnchorComponent>(Entity entity, XRGrabAnchorComponent &component) { CE_PROFILE_FUNCTION(); }
template <>
void Scene::OnComponentAdded<XRLocomotionComponent>(Entity entity, XRLocomotionComponent &component) { CE_PROFILE_FUNCTION(); }
template <>
void Scene::OnComponentAdded<XRUIPointerComponent>(Entity entity, XRUIPointerComponent &component) { CE_PROFILE_FUNCTION(); }
template <>
void Scene::OnComponentAdded<XRHandModelComponent>(Entity entity, XRHandModelComponent &component) { CE_PROFILE_FUNCTION(); }
template <>
void Scene::OnComponentAdded<XRAvatarComponent>(Entity entity, XRAvatarComponent &component) { CE_PROFILE_FUNCTION(); }

template <>
void Scene::OnComponentAdded<SelectableComponent>(Entity entity, SelectableComponent &component) { CE_PROFILE_FUNCTION(); }

template <>
void Scene::OnComponentAdded<EventSystemComponent>(Entity entity, EventSystemComponent &component) { CE_PROFILE_FUNCTION(); }

} // namespace CatEngine
