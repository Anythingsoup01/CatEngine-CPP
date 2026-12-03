#include "cepch.h" // IWYU pragma: keep

#include "ScriptGlue.h"
#include "CatEngine/Audio/AudioClip.h"
#include "CatEngine/Renderer/Mesh.h"
#include "CatEngine/Renderer/ExternalRendering.h"
#include "CatEngine/Scene/UI/EventSystem.h"
#include "CatEngine/Renderer/RenderAPI.h"
#include "CatEngine/Platform/Vulkan/VulkanContext.h"
#include "CatEngine/Audio/AudioEngine.h"
#include "CatEngine/AssetManager/AssetManager.h"

#include "CatEngine/Scene/SceneManager.h"
#include "CatEngine/Core/Application.h"
#include <sys/wait.h>
#include <unistd.h>
#include "CatEngine/Scripting/ScriptConsole.h"
#include "CatEngine/Animation/AvatarIK.h"
#include "CatEngine/XR/XR.h"
#include "CatEngine/XR/XRInternal.h"
#include "CatEngine/Editor/PanelManager.h"
#include "CatEngine/Editor/Panels/ConsolePanel.h"

#include "CatEngine/Core/Input.h"
#include "CatEngine/Core/KeyCodes.h"
#include "CatEngine/Core/MouseCodes.h"
#include "CatEngine/Math/Math.h"
#include "CatEngine/Scene/Entity.h"
#include "CatEngine/Scene/Scene.h"
#include "ScriptEngine.h"
#include "EditorScripting.h"

#include "CatEngine/Core/DataPath.h"
#include "CatEngine/Database/Database.h"
#include "CatEngine/Network/Network.h"
#include "CatEngine/Physics/Physics.h"
#include "CatEngine/Physics/PhysicsQueries.h"
#include "CatEngine/Project/Project.h"
#include "CatEngine/Packages/PackageManager.h"

#include "CatEngine/Scene/Components/Components.h"

#include <cxxabi.h>
#ifdef CE_PLATFORM_ANDROID
#include "CatEngine/Platform/Android/AndroidApp.h"
#include <android_native_app_glue.h>
#endif

namespace CatEngine {

static std::unordered_map<std::string, std::function<bool(Entity)>>
    s_EntityHasComponentFuncs;

#define CE_ADD_INTERNAL_CALL(Name)                                             \
  Capybara::Capybara::AddInternalCall(#Name, (void *)&Name)

static Entity GetEntity(UUID entityID) {
  CE_PROFILE_FUNCTION();
  Ref<Scene> scene = ScriptEngine::GetMutable().GetSceneContext();
  CE_ASSERT(scene);
  Entity entity = scene->GetEntityByUUID(entityID);
  CE_ASSERT(entity);
  return entity;
}

static bool Input_IsKeyPressed(KeyCode keyCode) {
  CE_PROFILE_FUNCTION();
  return Input::IsKeyPressed(keyCode);
}

static bool Input_IsKeyReleased(KeyCode keyCode) {
  CE_PROFILE_FUNCTION();
  return Input::IsKeyReleased(keyCode);
}

static const char *Input_GetTypedText() { return Input::GetTypedText().c_str(); }
static bool Input_WasKeyTyped(KeyCode key) { return Input::WasKeyTyped(key); }
static void Input_CaptureKeyboard() { Input::CaptureKeyboard(); }
static void Input_GetMouseWheel(glm::vec2 *out) {
  const auto [x, y] = Input::GetMouseWheel();
  *out = {x, y};
}
static void Input_SetCursorShape(int32_t shape) {
  Input::SetCursorShape(shape == 1 ? Input::CursorShape::Hand : shape == 2 ? Input::CursorShape::Text : Input::CursorShape::Arrow);
}

static bool Input_IsMouseButtonPressed(int32_t button) { CE_PROFILE_FUNCTION(); return Input::IsMouseButtonPressed((MouseCode)button); }
static bool Input_IsMouseButtonReleased(int32_t button) { CE_PROFILE_FUNCTION(); return Input::IsMouseButtonReleased((MouseCode)button); }

static void Input_GetMousePosition(glm::vec2 *out) {
  CE_PROFILE_FUNCTION();
  const auto [x, y] = Input::GetMousePosition();
  *out = {x, y};
}

static void Input_GetMouseDelta(glm::vec2 *out) {
  CE_PROFILE_FUNCTION();
  // This frame's movement (the same for every script that asks; a locked cursor too).
  const auto [x, y] = Input::GetMouseDelta();
  *out = {x, y};
}

static void Input_SetCursorLocked(bool locked) {
  CE_PROFILE_FUNCTION();
  Input::SetCursorLocked(locked); // (held off by the editor while the game isn't selected)
}
// Whether it's locked now: asked for, and not held off (the game view not selected, Escape).
static bool Input_IsCursorLocked() { return Input::IsCursorLockActive(); }
static void Input_SetCursorVisible(bool visible) { Input::SetCursorVisible(visible); }
static bool Input_IsCursorVisible() { return Input::IsCursorVisible(); }

#pragma region Object

static bool Object_HasComponent(UUID entityID, const char *componentType) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  // Unknown names (a typo in a script) answer false instead of throwing from .at().
  auto it = s_EntityHasComponentFuncs.find(componentType);
  CE_API_CHECK(it != s_EntityHasComponentFuncs.end(), "HasComponent: unknown component type '{}'", componentType);
  return it != s_EntityHasComponentFuncs.end() && it->second(entity);
}

std::string GetCleanClassName(const std::string& mangledName) {
  CE_PROFILE_FUNCTION();
  int status = 0;
  // Demangle the symbol using the Itanium C++ ABI
  char* demangled = abi::__cxa_demangle(mangledName.c_str(), nullptr, nullptr, &status);

  if (status == 0 && demangled) {
    std::string fullName(demangled);
    std::free(demangled); // __cxa_demangle allocates memory with malloc, must be freed

    // Find the last scope resolution operator "::" to strip namespaces
    size_t lastColon = fullName.rfind("::");
    if (lastColon != std::string::npos) {
      return fullName.substr(lastColon + 2); // Returns "PlayerController"
    }
    return fullName;
  }

  // Fallback if demangling fails
  return mangledName;
}

static bool Object_HasScript(UUID entityID, const char *scriptName) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  if (!entity.HasComponent<ScriptComponentContainer>())
    return false;

  auto &scc = entity.GetComponent<ScriptComponentContainer>();

  std::string demangledClassName = GetCleanClassName(scriptName);
  for (auto &script : scc.Scripts) {
    if (script.ClassName == demangledClassName) {
      return true;
    }
  }
  return false;
}

static void *Object_GetScript(UUID entityID, const char *scriptName) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  if (!entity.HasComponent<ScriptComponentContainer>())
    return nullptr;

  auto &scc = entity.GetComponent<ScriptComponentContainer>();
  std::string demangledClassName = GetCleanClassName(scriptName);
  for (auto &script : scc.Scripts) {
    if (script.ClassName == demangledClassName) {
      // Play mode: the running object. Edit mode: the edit-mode one, holding the inspector's values
      // (there's no running one), so editor tools can read other objects' scripts.
      Ref<Scene> scene = ScriptEngine::GetMutable().GetSceneContext();
      auto scriptInstance = scene && scene->IsRunning()
                                ? ScriptEngine::GetMutable().GetEntityScriptInstance(entityID, script.ScriptID)
                                : ScriptEngine::GetMutable().GetEditorInstance(entity, script);

      if (!scriptInstance || !scriptInstance->GetManagedObject())
        return nullptr;

      return scriptInstance->GetManagedObject()->RawMemory.data();
    }
  }
  return nullptr;
}

// (Scripts pass a C string: this took a std::string reference, reading the pointer as one.
// Nothing found is an empty Object, not an assert.)
static uint64_t Object_FindObjectByName(const char *name) {
  CE_PROFILE_FUNCTION();
  Ref<Scene> scene = ScriptEngine::GetMutable().GetSceneContext();
  if (!scene || !name)
    return 0;
  Entity entity = scene->FindEntityByName(name);
  return entity ? (uint64_t)entity.GetUUID() : 0;
}

#pragma region Application

// ---- Draw / UI pointer ----
static void Draw_Line(glm::vec3 *a, glm::vec3 *b, glm::vec4 *color) {
  if (Ref<Scene> scene = ScriptEngine::GetMutable().GetSceneContext(); scene && a && b && color)
    scene->AddScriptLine(*a, *b, *color);
}
static void UIPointer_SetRay(glm::vec3 *origin, glm::vec3 *direction, bool pressed, float maxDistance) {
  Ref<Scene> scene = ScriptEngine::GetMutable().GetSceneContext();
  if (scene && scene->IsRunning() && origin && direction)
    EventSystem::Get().SetRay(*origin, *direction, pressed, maxDistance);
}
// Where the pointer is on a UI element: pixels of its own (canvas units) from its top-left
// corner, and the same as 0..1 of its size. False when there's no pointer or it isn't laid out.
static bool UIPointer_GetPosition(uint64_t element, glm::vec2 *pixels, glm::vec2 *normalized) {
  Ref<Scene> scene = ScriptEngine::GetMutable().GetSceneContext();
  if (!scene || !scene->IsRunning())
    return false;
  const UIScreenRect *rect = scene->GetUIRect(element);
  glm::vec2 p;
  if (!rect || !rect->IsValid() || !EventSystem::Get().GetPointerOn(element, p))
    return false;
  const glm::vec2 fromTopLeft{p.x - rect->Min.x, rect->Max.y - p.y};
  if (pixels) *pixels = fromTopLeft;
  if (normalized) *normalized = fromTopLeft / rect->GetSize();
  return true;
}
static bool UIPointer_Raycast(glm::vec3 *origin, glm::vec3 *direction, float maxDistance, uint64_t *entity, glm::vec3 *point,
                              float *distance) {
  Ref<Scene> scene = ScriptEngine::GetMutable().GetSceneContext();
  if (!scene || !scene->IsRunning() || !origin || !direction)
    return false;
  const EventSystem::RayHit hit = EventSystem::Get().CastRay(*origin, *direction, maxDistance);
  if (entity) *entity = hit.Hit ? (uint64_t)hit.Entity : 0;
  if (point) *point = hit.Point;
  if (distance) *distance = hit.Distance;
  return hit.Hit;
}
static bool UIPointer_GetHit(uint64_t *entity, glm::vec3 *point, float *distance) {
  const EventSystem::RayHit &hit = EventSystem::Get().GetRayHit();
  if (entity) *entity = hit.Hit ? (uint64_t)hit.Entity : 0;
  if (point) *point = hit.Point;
  if (distance) *distance = hit.Distance;
  return hit.Hit;
}

// ---- Graphics (ExternalRendering) ----
struct ScriptVulkanHandles { // (CatScriptCore/Core/Graphics.h's VulkanHandles)
  uint64_t Instance, PhysicalDevice, Device, Queue;
  uint32_t QueueFamilyIndex, QueueIndex;
};
static int32_t Graphics_GetAPI() {
  switch (RenderAPI::Get()) {
    case RenderAPI::API::OpenGL: return 1;
    case RenderAPI::API::Vulkan: return 2;
    default: return 0;
  }
}
static bool Graphics_GetVulkanHandles(ScriptVulkanHandles *out) {
  if (!out || RenderAPI::Get() != RenderAPI::API::Vulkan)
    return false;
  VulkanContext &ctx = VulkanContext::Get();
  *out = {(uint64_t)ctx.GetInstance(), (uint64_t)ctx.GetPhysicalDevice(), (uint64_t)ctx.GetDevice(), (uint64_t)ctx.GetQueue(),
          ctx.GetQueueFamily(), 0};
  return true;
}
static void Graphics_Finish() { ExternalRendering::WaitForGPU(); }
// (Held by the thread that took it, until it gives it back: one each time it was taken.)
static thread_local std::vector<std::unique_lock<std::recursive_mutex>> t_QueueLocks;
static void Graphics_LockQueue() {
  if (RenderAPI::Get() == RenderAPI::API::Vulkan && VulkanContext::IsAlive())
    t_QueueLocks.push_back(VulkanContext::Get().LockQueue());
}
static void Graphics_UnlockQueue() {
  if (!t_QueueLocks.empty())
    t_QueueLocks.pop_back();
}
static uint32_t RenderTexture_Create(uint32_t w, uint32_t h) { return ExternalRendering::CreateTarget(w, h); }
static void RenderTexture_Release(uint32_t id) { ExternalRendering::ReleaseTarget(id); }
static uint64_t RenderTexture_GetTexture(uint32_t id) { return ExternalRendering::GetTargetTexture(id); }
static void RenderTexture_SetRenderLayers(uint32_t id, uint32_t mask) { ExternalRendering::SetTargetRenderLayers(id, mask); }
static void RenderTexture_RenderScene(uint32_t id, glm::vec3 *position, glm::vec4 *rotation, glm::vec4 *fov, float nearClip, float farClip) {
  if (!position || !rotation || !fov)
    return;
  ExternalRendering::QueueRender(id, ScriptEngine::GetMutable().GetSceneContext(), *position,
                                 glm::quat(rotation->w, rotation->x, rotation->y, rotation->z), *fov, nearClip, farClip);
}
// ---- Dynamic textures: pixels scripts fill (a web page, a video frame) ----
static uint64_t DynamicTexture_Create(uint32_t width, uint32_t height) {
  if (width == 0 || height == 0 || width > 16384 || height > 16384)
    return 0;
  TextureSpecification spec;
  spec.Width = width;
  spec.Height = height;
  spec.Format = ImageFormat::RGBA8;
  spec.MinFilter = spec.MagFilter = TextureParameter::Linear;
  spec.WrapOption = TextureWrapParameter::ClampToEdge;
  spec.GenerateMips = false;
  Ref<Texture2D> texture = Texture2D::Create(spec);
  return texture ? (uint64_t)AssetManager::AddRuntimeAsset(texture) : 0;
}
static Ref<Texture2D> DynamicTexture(uint64_t handle) {
  Ref<Asset> asset = AssetManager::GetRuntimeAsset(handle);
  return asset && asset->GetType() == AssetType::Texture2D ? std::static_pointer_cast<Texture2D>(asset) : nullptr;
}
// RGBA, 4 bytes a pixel, rows top first: the whole texture.
static bool DynamicTexture_SetPixels(uint64_t handle, const void *rgba, uint64_t size) {
  Ref<Texture2D> texture = DynamicTexture(handle);
  if (!texture || !rgba)
    return false;
  const auto &spec = texture->GetSpecification();
  if (size != (uint64_t)spec.Width * spec.Height * 4)
    return false;
  Buffer view; // (the script's pixels, not copied: SetData copies them on)
  view.Data = (void *)rgba;
  view.Size = size;
  texture->SetData(view);
  return true;
}
static bool DynamicTexture_Resize(uint64_t handle, uint32_t width, uint32_t height) {
  Ref<Texture2D> texture = DynamicTexture(handle);
  if (!texture || width == 0 || height == 0 || width > 16384 || height > 16384)
    return false;
  TextureSpecification spec = texture->GetSpecification();
  if (spec.Width == width && spec.Height == height)
    return true;
  spec.Width = width;
  spec.Height = height;
  texture->RecreateTextureWithNewSpecification(spec, Buffer());
  return true;
}
static void DynamicTexture_Release(uint64_t handle) {
  if (DynamicTexture(handle))
    AssetManager::RemoveRuntimeAsset(handle);
}
static bool RenderTexture_CopyToVulkanImage(uint32_t id, uint64_t image, uint32_t w, uint32_t h, int32_t layout) {
  return ExternalRendering::QueueCopyToVulkanImage(id, image, w, h, layout);
}

// ---- Audio ----
static Entity AudioEntity(UUID id, Ref<Scene> &scene) {
  scene = ScriptEngine::GetMutable().GetSceneContext();
  Entity e = scene ? scene->GetEntityByUUID(id) : Entity{};
  return e && e.HasComponent<AudioSourceComponent>() ? e : Entity{};
}
static void AudioSource_Play(UUID id) { Ref<Scene> s; if (Entity e = AudioEntity(id, s)) s->PlayAudio(e); }
static void AudioSource_Pause(UUID id) { Ref<Scene> s; if (Entity e = AudioEntity(id, s)) s->PauseAudio(e); }
static void AudioSource_Stop(UUID id) { Ref<Scene> s; if (Entity e = AudioEntity(id, s)) s->StopAudio(e); }
static bool AudioSource_IsPlaying(UUID id) { Ref<Scene> s; Entity e = AudioEntity(id, s); return e && s->IsAudioPlaying(e); }
static void AudioSource_PlayOneShot(UUID id, float volume) {
  Ref<Scene> s;
  Entity e = AudioEntity(id, s);
  if (!e)
    return;
  const auto &src = e.GetComponent<AudioSourceComponent>();
  if (src.Clip && AssetManager::IsAssetHandleValid(src.Clip) && AssetManager::GetAssetType(src.Clip) == AssetType::AudioClip)
    if (Ref<AudioClip> clip = AssetManager::GetAsset<AudioClip>(src.Clip))
      AudioEngine::PlayOneShot(clip->GetPath(), src.Bus, std::max(volume, 0.0f) * src.Volume);
}
static void AudioSource_GetVolume(UUID id, float *out) { Ref<Scene> s; if (Entity e = AudioEntity(id, s)) *out = e.GetComponent<AudioSourceComponent>().Volume; }
static void AudioSource_SetVolume(UUID id, float *in) { Ref<Scene> s; if (Entity e = AudioEntity(id, s)) e.GetComponent<AudioSourceComponent>().Volume = std::max(*in, 0.0f); }
static void AudioSource_GetPitch(UUID id, float *out) { Ref<Scene> s; if (Entity e = AudioEntity(id, s)) *out = e.GetComponent<AudioSourceComponent>().Pitch; }
static void AudioSource_SetPitch(UUID id, float *in) { Ref<Scene> s; if (Entity e = AudioEntity(id, s)) e.GetComponent<AudioSourceComponent>().Pitch = std::clamp(*in, 0.01f, 8.0f); }
static void AudioSource_GetLoop(UUID id, bool *out) { Ref<Scene> s; if (Entity e = AudioEntity(id, s)) *out = e.GetComponent<AudioSourceComponent>().Loop; }
static void AudioSource_SetLoop(UUID id, bool *in) { Ref<Scene> s; if (Entity e = AudioEntity(id, s)) e.GetComponent<AudioSourceComponent>().Loop = *in; }
static void Audio_SetBusVolume(const char *bus, float db) { if (bus) AudioEngine::SetBusVolume(bus, db); }
static float Audio_GetBusVolume(const char *bus) { return bus ? AudioEngine::GetBusVolume(bus) : 0.0f; }
static void Audio_SetBusMute(const char *bus, bool mute) { if (bus) AudioEngine::SetBusMute(bus, mute); }

static uint64_t AudioSource_GetClip(UUID id) { Ref<Scene> s; Entity e = AudioEntity(id, s); return e ? (uint64_t)e.GetComponent<AudioSourceComponent>().Clip : 0; }
static void AudioSource_SetClip(UUID id, uint64_t clip) {
  Ref<Scene> s;
  if (Entity e = AudioEntity(id, s)) {
    s->StopAudio(e);
    e.GetComponent<AudioSourceComponent>().Clip = clip; // (the next update makes its sound)
  }
}
static float AudioSource_GetTime(UUID id) { Ref<Scene> s; Entity e = AudioEntity(id, s); return e ? s->GetAudioTime(e) : 0.0f; }
static Ref<AudioClip> ClipAsset(uint64_t handle) {
  if (handle == 0 || !AssetManager::IsAssetHandleValid(handle) || AssetManager::GetAssetType(handle) != AssetType::AudioClip)
    return nullptr;
  return AssetManager::GetAsset<AudioClip>(handle);
}
static void Audio_PlayClip(uint64_t clip, const char *bus, float volume) {
  if (Ref<AudioClip> c = ClipAsset(clip))
    AudioEngine::PlayOneShot(c->GetPath(), bus ? bus : "Master", std::max(volume, 0.0f));
}
static float AudioClip_GetDuration(uint64_t clip) { Ref<AudioClip> c = ClipAsset(clip); return c ? c->GetDuration() : 0.0f; }
static Entity SceneEntityWith(UUID id, bool (*has)(Entity)) {
  Ref<Scene> scene = ScriptEngine::GetMutable().GetSceneContext();
  Entity e = scene ? scene->GetEntityByUUID(id) : Entity{};
  return e && has(e) ? e : Entity{};
}
static bool HasListener(Entity e) { return e.HasComponent<AudioListenerComponent>(); }
// ---- Avatar ----
static bool HasAvatar(Entity e) { return e.HasComponent<AvatarComponent>(); }

// ---- XR (the engine's: CatScriptCore/XR/XR.h) ----
namespace {
struct ScriptXRPose { // (the script core's XRPose: Vector3, Vector4 x y z w, bool)
  float P[3];
  float Q[4];
  bool Valid;
};
ScriptXRPose ToScript(const XRPose &pose) {
  return {{pose.Position.x, pose.Position.y, pose.Position.z},
          {pose.Rotation.x, pose.Rotation.y, pose.Rotation.z, pose.Rotation.w},
          pose.Valid};
}
XRPose FromScript(const void *data) {
  const auto *s = static_cast<const ScriptXRPose *>(data);
  return MakeXRPose({s->P[0], s->P[1], s->P[2]}, glm::quat(s->Q[3], s->Q[0], s->Q[1], s->Q[2]), s->Valid);
}
XRHand HandOf(int32_t hand) { return hand == 1 ? XRHand::Right : XRHand::Left; }
} // namespace

static int32_t XR_GetFlags() {
  return (XR::IsRunning() ? 1 : 0) | (XR::IsSimulated() ? 2 : 0) | (XR::IsFocused() && XR::IsActive() ? 4 : 0) |
         (XR::IsPassthroughWanted() ? 8 : 0);
}
static const char *XR_GetName(int32_t which) { return (which == 0 ? XR::GetRuntimeName() : XR::GetSystemName()).c_str(); }
static uint64_t XR_GetRig() { return XR::GetRig(); }
static void XR_GetPose(int32_t what, int32_t hand, int32_t joint, void *out) {
  XRPose pose;
  switch (what) {
  case 0: pose = XR::GetHeadPose(); break;
  case 1: pose = XR::GetHandPose(HandOf(hand)); break;
  case 2: pose = XR::GetAimPose(HandOf(hand)); break;
  default: pose = XR::GetJoint(HandOf(hand), (XRHandJoint)joint); break;
  }
  *static_cast<ScriptXRPose *>(out) = ToScript(pose);
}
static void XR_ToWorld(const void *in, void *out) { *static_cast<ScriptXRPose *>(out) = ToScript(XR::ToWorld(FromScript(in))); }
static bool XR_GetRigTransform(glm::vec3 *position, glm::vec4 *rotation) {
  glm::vec3 p;
  glm::quat q;
  if (!XRDetail::RigTransform(p, q))
    return false;
  *position = p;
  *rotation = {q.x, q.y, q.z, q.w};
  return true;
}
static void XR_GetHandVelocity(int32_t hand, glm::vec3 *out) { *out = XR::GetHandVelocity(HandOf(hand)); }
static int32_t XR_GetHandInt(int32_t hand, int32_t what, int32_t index) {
  const XRHand h = HandOf(hand);
  switch (what) {
  case 0: return (int32_t)XR::GetInputSource(h);
  case 1: return XR::IsHandTracked(h);
  case 2: return XR::HasHandJoints(h);
  case 3: return (int32_t)(index ? XR::GetPreviousGesture(h) : XR::GetGesture(h));
  case 4: return XR::IsPinching(h, (XRFinger)index);
  case 5: return XR::WasPinching(h, (XRFinger)index);
  case 6: return (int32_t)(index ? XR::GetPassthroughMode() : XR::GetPassthroughAvailable());
  case 7: return (int32_t)XR::GetDevice();
  case 8: return (int32_t)XR::GetPersistence();
  default: return 0;
  }
}
static float XR_GetHandFloat(int32_t hand, int32_t what, int32_t index) {
  const XRHand h = HandOf(hand);
  switch (what) {
  case 0: return XR::GetTrigger(h);
  case 1: return XR::GetGrip(h);
  case 2: return XR::GetPinch(h);
  case 3: return XR::GetFist(h);
  case 4: return XR::GetJointRadius(h, (XRHandJoint)index);
  case 5: return XR::GetFingerCurl(h, (XRFinger)index);
  case 6: return XR::GetFingerPinch(h, (XRFinger)index);
  default: return 0.0f;
  }
}
static void XR_GetThumbstick(int32_t hand, glm::vec2 *out) { *out = XR::GetThumbstick(HandOf(hand)); }
static bool XR_GetButton(int32_t hand, int32_t button, int32_t which) {
  const XRHand h = HandOf(hand);
  if (which == 2)
    return XR::IsTouched(h, (XRTouch)button);
  const bool down = XR::IsButtonDown(h, (XRButton)button);
  if (which == 0)
    return down;
  return down ? !XR::WasPressed(h, (XRButton)button) : XR::WasReleased(h, (XRButton)button); // (last frame's)
}
static const char *XR_GetControllerProfile(int32_t hand) { return XR::GetControllerProfile(HandOf(hand)).c_str(); }
static uint64_t XR_GetHeld(int32_t hand) { return XR::GetHeld(HandOf(hand)); }
static bool XR_Grab(int32_t hand, UUID id, UUID anchor) { return XR::Grab(GetEntity(id), HandOf(hand), anchor); }
static void XR_Vibrate(int32_t hand, float amplitude, float duration) { XR::Vibrate(HandOf(hand), amplitude, duration); }
static void XR_SetTouchOnly(uint64_t root, bool touchOnly) { XR::SetTouchOnly(root, touchOnly); }
static bool XR_IsTouchOnly(uint64_t object) { return XR::IsTouchOnly(object); }
static void XR_SetPassthrough(bool on) { XR::SetPassthrough(on); }
static void XRAnchors_Save(const char *name, const void *pose) { XR::SaveAnchor(name ? name : "", FromScript(pose)); }
static bool XRAnchors_Get(const char *name, void *out) {
  XRPose pose;
  if (!XR::GetAnchor(name ? name : "", pose))
    return false;
  *static_cast<ScriptXRPose *>(out) = ToScript(pose);
  return true;
}
static bool XRAnchors_Query(const char *name, int32_t what) {
  const std::string n = name ? name : "";
  return what == 0 ? XR::HasAnchor(n) : XR::IsAnchored(n);
}
static void XRAnchors_Erase(const char *name) { XR::EraseAnchor(name ? name : ""); }
static void XRSimulator_SetPose(int32_t what, int32_t hand, const void *a, const void *b) {
  if (what == 0)
    XR::SimulateHead(FromScript(a));
  else
    XR::SimulateHand(HandOf(hand), FromScript(a), FromScript(b));
}
static void XRSimulator_SetValue(int32_t what, int32_t hand, float x, float y) {
  if (what == 0)
    XR::SimulateTrigger(HandOf(hand), x);
  else if (what == 1)
    XR::SimulateGrip(HandOf(hand), x);
  else
    XR::SimulateThumbstick(HandOf(hand), {x, y});
}
static void XRSimulator_SetButton(int32_t hand, int32_t button, bool down) { XR::SimulateButton(HandOf(hand), (XRButton)button, down); }
static void XRSimulator_SetHandTracking(int32_t hand, bool tracked, const float *curls, float pinch, int32_t finger) {
  std::array<float, 5> c{};
  if (curls)
    std::copy(curls, curls + 5, c.begin());
  XR::SimulateHandTracking(HandOf(hand), tracked, c, pinch, (XRFinger)std::clamp(finger, 0, (int32_t)XRFinger::Count - 1));
}
static void XRSimulator_Release() { XR::ReleaseSimulator(); }
static int32_t XRGrabbable_GetHeldBy(UUID id) {
  const Entity e = GetEntity(id);
  return e && e.HasComponent<XRGrabbableComponent>() ? e.GetComponent<XRGrabbableComponent>().HeldBy : -1;
}
static void XRGrabbable_GetPinned(UUID id, bool *out) {
  const Entity e = GetEntity(id);
  if (e && e.HasComponent<XRGrabbableComponent>())
    *out = e.GetComponent<XRGrabbableComponent>().Pinned;
}
static void XRGrabbable_SetPinned(UUID id, bool *in) {
  const Entity e = GetEntity(id);
  if (e && e.HasComponent<XRGrabbableComponent>()) {
    auto &g = e.GetComponent<XRGrabbableComponent>();
    g.Pinned = *in && g.HeldBy >= 0; // (only while it's held: letting go unpins it)
  }
}
static int32_t XRGrabbable_GetSecondHand(UUID id) {
  const Entity e = GetEntity(id);
  return e && e.HasComponent<XRGrabbableComponent>() ? e.GetComponent<XRGrabbableComponent>().SecondHand : -1;
}
static uint64_t XRGrabbable_GetAnchor(UUID id, int32_t hand) {
  const Entity e = GetEntity(id);
  if (!e || !e.HasComponent<XRGrabbableComponent>() || hand < 0 || hand > 1)
    return 0;
  const auto &g = e.GetComponent<XRGrabbableComponent>();
  return g.HeldBy == hand || g.SecondHand == hand ? g.Anchor[hand] : 0;
}
static int32_t XRGrabbable_GetGripStrength(UUID id) { return (int32_t)XR::GetGripStrength(GetEntity(id)); }
// The XR Grab Anchor's fields.
#define CE_GRAB_ANCHOR_PROPERTY(Field, Type, Stored, Clamp)                                                                 \
  static void XRGrabAnchor_Get##Field(UUID id, Type *out) {                                                              \
    const Entity e = GetEntity(id);                                                                                      \
    if (e && e.HasComponent<XRGrabAnchorComponent>())                                                                    \
      *out = (Type)e.GetComponent<XRGrabAnchorComponent>().Field;                                                        \
  }                                                                                                                      \
  static void XRGrabAnchor_Set##Field(UUID id, Type *in) {                                                               \
    const Entity e = GetEntity(id);                                                                                      \
    if (e && e.HasComponent<XRGrabAnchorComponent>())                                                                    \
      e.GetComponent<XRGrabAnchorComponent>().Field = (Stored)(Clamp);                                                   \
  }
CE_GRAB_ANCHOR_PROPERTY(Strength, int32_t, XRGripStrength, std::clamp(*in, 0, 2))
CE_GRAB_ANCHOR_PROPERTY(Length, float, float, std::max(*in, 0.0f))
CE_GRAB_ANCHOR_PROPERTY(Radius, float, float, std::max(*in, 0.001f))
CE_GRAB_ANCHOR_PROPERTY(Hand, int32_t, int32_t, std::clamp(*in, -1, 1))
#undef CE_GRAB_ANCHOR_PROPERTY
static void XRLocomotion_GetMoveSpeed(UUID id, float *out) {
  const Entity e = GetEntity(id);
  if (e && e.HasComponent<XRLocomotionComponent>())
    *out = e.GetComponent<XRLocomotionComponent>().MoveSpeed;
}
static void XRLocomotion_SetMoveSpeed(UUID id, float *in) {
  const Entity e = GetEntity(id);
  if (e && e.HasComponent<XRLocomotionComponent>())
    e.GetComponent<XRLocomotionComponent>().MoveSpeed = std::max(0.0f, *in);
}
// The XR Locomotion's turning.
#define CE_LOCOMOTION_PROPERTY(Field, Type, Stored, Clamp)                                                                   \
  static void XRLocomotion_Get##Field(UUID id, Type *out) {                                                              \
    const Entity e = GetEntity(id);                                                                                      \
    if (e && e.HasComponent<XRLocomotionComponent>())                                                                    \
      *out = (Type)e.GetComponent<XRLocomotionComponent>().Field;                                                        \
  }                                                                                                                      \
  static void XRLocomotion_Set##Field(UUID id, Type *in) {                                                               \
    const Entity e = GetEntity(id);                                                                                      \
    if (e && e.HasComponent<XRLocomotionComponent>())                                                                    \
      e.GetComponent<XRLocomotionComponent>().Field = (Stored)(Clamp);                                                   \
  }
CE_LOCOMOTION_PROPERTY(TurnMode, int32_t, XRTurnMode, std::clamp(*in, 0, 2))
CE_LOCOMOTION_PROPERTY(SnapAngle, float, float, std::clamp(*in, 1.0f, 180.0f))
CE_LOCOMOTION_PROPERTY(TurnSpeed, float, float, std::max(*in, 0.0f))
#undef CE_LOCOMOTION_PROPERTY
static bool XRAvatar_IsDriving(UUID id) {
  const Entity e = GetEntity(id);
  return e && e.HasComponent<XRAvatarComponent>() && e.GetComponent<XRAvatarComponent>().Driving;
}

// ---- Databases, passwords, the data folder (API 19) ----
static uint32_t Database_Open(const char *path) { return path ? Database::Open(path) : 0; }
static void Database_Close(uint32_t db) { Database::Close(db); }
static uint32_t Database_Prepare(uint32_t db, const char *sql) { return sql ? Database::Prepare(db, sql) : 0; }
static bool Database_Bind(uint32_t stmt, int32_t index, int32_t type, int64_t integer, double real, const uint8_t *data, int32_t size) {
  return Database::Bind(stmt, index, (Database::ValueType)type, integer, real, data, size);
}
static int32_t Database_Step(uint32_t stmt) { return Database::Step(stmt); }
static bool Database_Reset(uint32_t stmt) { return Database::Reset(stmt); }
static void Database_Finalize(uint32_t stmt) { Database::Finalize(stmt); }
static int32_t Database_ColumnCount(uint32_t stmt) { return Database::ColumnCount(stmt); }
static const char *Database_ColumnName(uint32_t stmt, int32_t column) { return Database::ColumnName(stmt, column); }
static int32_t Database_ColumnType(uint32_t stmt, int32_t column) { return (int32_t)Database::ColumnType(stmt, column); }
static int64_t Database_ColumnInteger(uint32_t stmt, int32_t column) { return Database::ColumnInteger(stmt, column); }
static double Database_ColumnReal(uint32_t stmt, int32_t column) { return Database::ColumnReal(stmt, column); }
static int32_t Database_ColumnBytes(uint32_t stmt, int32_t column, const uint8_t **data) { return Database::ColumnBytes(stmt, column, data); }
// what: 0 the last inserted row's ID, 1 the rows the last statement changed
static int64_t Database_GetInfo(uint32_t db, int32_t what) { return what == 0 ? Database::LastInsertID(db) : Database::Changes(db); }
static const char *Database_LastError(uint32_t db) { return Database::LastError(db); }
static std::string s_PasswordHash;
static const char *Crypto_HashPassword(const char *password) {
  s_PasswordHash = password ? Crypto::HashPassword(password) : std::string();
  return s_PasswordHash.c_str();
}
static bool Crypto_VerifyPassword(const char *password, const char *stored) {
  return password && stored && Crypto::VerifyPassword(password, stored);
}
static bool Crypto_RandomBytes(uint8_t *out, int32_t count) { return out && count > 0 && Crypto::RandomBytes(out, (size_t)count); }
static std::string s_DataPath;
static const char *Application_GetDataPath() {
  s_DataPath = GetDataPath().string();
  return s_DataPath.c_str();
}

static void Avatar_SetTracking(UUID id, glm::vec3 *positions, glm::vec3 *rotations) {
  Entity e = SceneEntityWith(id, HasAvatar);
  if (!e || !positions || !rotations)
    return;
  const glm::quat q[3] = {glm::quat(rotations[0]), glm::quat(rotations[1]), glm::quat(rotations[2])};
  const bool given[3] = {true, true, true};
  SetAvatarTracking(e, positions, q, given);
}
static void Avatar_SetTrackingFromObjects(UUID id, uint64_t head, uint64_t left, uint64_t right) {
  Entity e = SceneEntityWith(id, HasAvatar);
  if (!e)
    return;
  glm::vec3 p[3]{};
  glm::quat q[3]{glm::quat(1, 0, 0, 0), glm::quat(1, 0, 0, 0), glm::quat(1, 0, 0, 0)};
  bool given[3] = {false, false, false};
  const uint64_t ids[3] = {head, left, right};
  for (int i = 0; i < 3; ++i) {
    Entity o = ids[i] ? e.GetScene()->GetEntityByUUID(ids[i]) : Entity{};
    if (!o)
      continue;
    glm::vec3 r, s;
    Math::DecomposeTransform(o.GetWorldTransform(), p[i], r, s);
    q[i] = glm::quat(r);
    given[i] = true;
  }
  if (given[0] || given[1] || given[2])
    SetAvatarTracking(e, p, q, given);
}
static void Avatar_SetGrip(UUID id, float left, float right) {
  if (Entity e = SceneEntityWith(id, HasAvatar)) {
    auto &t = e.GetComponent<AvatarComponent>().Tracking;
    t.LeftGrip = std::clamp(left, 0.0f, 1.0f);
    t.RightGrip = std::clamp(right, 0.0f, 1.0f);
  }
}
// The person's size the avatar is posed at (API 24).
static void Avatar_SetSize(UUID id, float scale, float armScale) {
  if (Entity e = SceneEntityWith(id, HasAvatar)) {
    auto &t = e.GetComponent<AvatarComponent>().Tracking;
    t.Scale = std::clamp(scale, 0.25f, 4.0f);
    t.ArmScale = std::clamp(armScale, 0.5f, 2.0f);
  }
}
static bool Avatar_GetSize(UUID id, float *scale, float *armScale) {
  Entity e = SceneEntityWith(id, HasAvatar);
  if (!e)
    return false;
  const auto &t = e.GetComponent<AvatarComponent>().Tracking;
  if (scale)
    *scale = t.Scale;
  if (armScale)
    *armScale = t.ArmScale;
  return true;
}
static bool XRAvatar_Measure(UUID id, float *scale, float *armScale, bool *arms) {
  float s = 1.0f, a = 1.0f;
  bool got = false;
  const bool ok = XR::MeasureAvatar(GetEntity(id), s, a, got);
  if (scale)
    *scale = s;
  if (armScale)
    *armScale = a;
  if (arms)
    *arms = got;
  return ok;
}
static bool Avatar_IsTracked(UUID id) {
  Entity e = SceneEntityWith(id, HasAvatar);
  return e && e.GetComponent<AvatarComponent>().Tracked;
}
// Where a tracked point is now, in the world (point: 0 head, 1 left hand, 2 right hand; rotation
// as Euler radians) and its grip (hands): what its controller sent, on every peer (API 19).
static bool Avatar_GetTracking(UUID id, int32_t point, glm::vec3 *position, glm::vec3 *rotation, float *grip) {
  Entity e = SceneEntityWith(id, HasAvatar);
  if (!e || point < 0 || point > 2)
    return false;
  const auto &a = e.GetComponent<AvatarComponent>();
  const glm::mat4 world = e.GetWorldTransform();
  glm::vec3 p, r, s;
  Math::DecomposeTransform(world, p, r, s);
  const glm::vec3 local[3] = {a.Tracking.HeadPosition, a.Tracking.LeftPosition, a.Tracking.RightPosition};
  const glm::quat turn[3] = {a.Tracking.HeadRotation, a.Tracking.LeftRotation, a.Tracking.RightRotation};
  if (position)
    *position = glm::vec3(world * glm::vec4(local[point], 1.0f));
  if (rotation)
    *rotation = glm::eulerAngles(glm::normalize(glm::quat(r) * turn[point]));
  if (grip)
    *grip = point == 1 ? a.Tracking.LeftGrip : point == 2 ? a.Tracking.RightGrip : 0.0f;
  return a.Tracked;
}

static bool HasAnimator(Entity e) { return e.HasComponent<AnimatorComponent>(); }
static void AudioListener_GetActive(UUID id, bool *out) { if (Entity e = SceneEntityWith(id, HasListener)) *out = e.GetComponent<AudioListenerComponent>().Active; }
static void AudioListener_SetActive(UUID id, bool *in) { if (Entity e = SceneEntityWith(id, HasListener)) e.GetComponent<AudioListenerComponent>().Active = *in; }

// ---- Animation ----
static Ref<AnimationClip> AnimClipAsset(uint64_t handle) {
  if (handle == 0 || !AssetManager::IsAssetHandleValid(handle) || AssetManager::GetAssetType(handle) != AssetType::AnimationClip)
    return nullptr;
  return AssetManager::GetAsset<AnimationClip>(handle);
}
static float AnimationClip_GetDuration(uint64_t clip) { auto c = AnimClipAsset(clip); return c ? c->Duration : 0.0f; }
static bool AnimationClip_IsLooping(uint64_t clip) { auto c = AnimClipAsset(clip); return c && c->Loop; }
static Ref<AnimatorController> ControllerOf(Entity e) {
  const AssetHandle h = e.GetComponent<AnimatorComponent>().Controller;
  if (h == 0 || !AssetManager::IsAssetHandleValid(h) || AssetManager::GetAssetType(h) != AssetType::AnimatorController)
    return nullptr;
  return AssetManager::GetAsset<AnimatorController>(h);
}
static AnimatorPlayback *PlaybackOf(UUID id, Entity *out = nullptr) {
  Entity e = SceneEntityWith(id, HasAnimator);
  if (out)
    *out = e;
  return e ? e.GetScene()->GetAnimatorPlayback(e) : nullptr;
}
static void Animator_SetFloat(UUID id, const char *name, float value) { if (auto *p = PlaybackOf(id); p && name) p->Values[name] = value; }
static void Animator_SetTrigger(UUID id, const char *name, bool set) {
  if (auto *p = PlaybackOf(id); p && name)
    set ? (void)p->Triggers.insert(name) : (void)p->Triggers.erase(name);
}
static float Animator_GetFloat(UUID id, const char *name) {
  Entity e;
  auto *p = PlaybackOf(id, &e);
  if (!p || !name)
    return 0.0f;
  if (auto it = p->Values.find(name); it != p->Values.end())
    return it->second;
  if (auto c = ControllerOf(e))
    if (const AnimParam *param = c->FindParam(name))
      return p->Triggers.contains(name) ? 1.0f : param->Default;
  return 0.0f;
}
static void Animator_Play(UUID id, const char *state, float blend) {
  Entity e;
  auto *p = PlaybackOf(id, &e);
  auto c = p ? ControllerOf(e) : nullptr;
  const int index = c && state ? c->FindState(state) : -1;
  if (index < 0)
    return;
  if (p->State < 0)
    p->Reset(*c);
  if (blend <= 0.0f) {
    p->State = index;
    p->Time = 0.0f;
    p->Next = -1;
  } else {
    p->Next = index;
    p->NextTime = 0.0f;
    p->Blend = 0.0f;
    p->BlendDuration = blend;
  }
}
static bool Animator_IsInState(UUID id, const char *state) {
  Entity e;
  auto *p = PlaybackOf(id, &e);
  auto c = p ? ControllerOf(e) : nullptr;
  return c && state && p->State >= 0 && p->State < (int)c->States.size() && c->States[p->State].Name == state;
}
static const char *Animator_GetStateName(UUID id) {
  Entity e;
  auto *p = PlaybackOf(id, &e);
  auto c = p ? ControllerOf(e) : nullptr;
  return c && p->State >= 0 && p->State < (int)c->States.size() ? c->States[p->State].Name.c_str() : "";
}
static float Animator_GetStateTime(UUID id) { auto *p = PlaybackOf(id); return p ? p->Time : 0.0f; }
static bool Animator_IsInTransition(UUID id) { auto *p = PlaybackOf(id); return p && p->Next >= 0; }
static void Animator_GetSpeed(UUID id, float *out) { if (Entity e = SceneEntityWith(id, HasAnimator)) *out = e.GetComponent<AnimatorComponent>().Speed; }
static void Animator_SetSpeed(UUID id, float *in) { if (Entity e = SceneEntityWith(id, HasAnimator)) e.GetComponent<AnimatorComponent>().Speed = *in; }
static uint64_t Animator_GetController(UUID id) { Entity e = SceneEntityWith(id, HasAnimator); return e ? (uint64_t)e.GetComponent<AnimatorComponent>().Controller : 0; }
static void Animator_SetController(UUID id, uint64_t controller) {
  Entity e;
  auto *p = PlaybackOf(id, &e);
  if (!e)
    return;
  e.GetComponent<AnimatorComponent>().Controller = controller;
  if (p)
    p->State = -1; // (starts over in the new one's default state)
}

static void Application_Quit() { Application::Get().RequestQuit(); }
static bool Application_IsEditor() { return Application::Get().IsEditor(); }
static bool Application_IsHeadless() { return Application::Get().IsHeadless(); }
static bool Application_IsPlaying() {
  Ref<Scene> scene = ScriptEngine::GetMutable().GetSceneContext();
  return scene && scene->IsRunning();
}
// The game's view: the window in a player, the game view in the editor.
static void Application_GetScreenSize(glm::vec2 *out) {
  Ref<Scene> scene = ScriptEngine::GetMutable().GetSceneContext();
  glm::uvec2 size = scene ? scene->GetViewportSize() : glm::uvec2(0);
  if (size.x == 0 || size.y == 0)
    size = {Application::Get().GetWindow().GetWidth(), Application::Get().GetWindow().GetHeight()};
  *out = glm::vec2(size);
}
// (The editor's own window isn't the game's: fullscreen and the title are for a player.)
static void Application_SetFullscreen(bool fullscreen) {
  if (Application::Get().IsEditor())
    CE_API_WARN("Application::SetFullscreen: only in a built game (the editor's window stays as it is)");
  else
    Application::Get().GetWindow().SetFullscreen(fullscreen);
}
static bool Application_IsFullscreen() { return Application::Get().GetWindow().IsFullscreen(); }
static void Application_SetTitle(const char *title) {
  if (title && !Application::Get().IsEditor())
    Application::Get().GetWindow().SetTitle(title);
}
static float Application_GetTime() { return Time::GetTime(); }
static int64_t Application_GetFrameCount() { return (int64_t)Application::Get().GetFrameCount(); }
static std::string s_ProductName;
static const char *Application_GetProductName() {
  s_ProductName.clear();
  if (Project::GetActive())
    s_ProductName = Project::GetConfig().Player.Title.empty() ? Project::GetConfig().Name : Project::GetConfig().Player.Title;
  return s_ProductName.c_str();
}
// The project's Assets folder, absolute (packages find their own files under Packages/<Name>).
static std::string s_AssetsPath;
static const char *Application_GetAssetsPath() {
  s_AssetsPath = Project::GetActive() ? std::filesystem::absolute(Project::GetAssetDirectory()).lexically_normal().string() : std::string();
  return s_AssetsPath.c_str();
}
// The Java VM and activity, on Android (NativeActivity's).
static bool Application_GetAndroidContext(void **javaVM, void **activity) {
#ifdef CE_PLATFORM_ANDROID
  if (android_app *app = Android::GetApp(); app && app->activity) {
    if (javaVM)
      *javaVM = app->activity->vm;
    if (activity)
      *activity = app->activity->clazz;
    return true;
  }
#else
  (void)javaVM;
  (void)activity;
#endif
  return false;
}
// A package's setting for the project (null: neither set nor declared by an installed package).
static std::string s_PackageSetting;
static const char *Application_GetPackageSetting(const char *package, const char *name) {
  if (!package || !name || !Project::GetActive())
    return nullptr;
  const auto &all = Project::GetConfig().PackageSettings;
  if (auto p = all.find(package); p != all.end())
    if (auto s = p->second.find(name); s != p->second.end())
      return (s_PackageSetting = s->second).c_str();
  for (const InstalledPackage &p : PackageManager::GetInstalled())
    if (p.Manifest.Name == package)
      for (const auto &s : p.Manifest.Settings)
        if (s.Name == name)
          return (s_PackageSetting = s.Default).c_str();
  return nullptr;
}
// In the user's browser (or whatever opens the link). Only web links and files: nothing run.
static void Application_OpenURL(const char *url) {
  if (!url)
    return;
  const std::string link = url;
  if (!(link.starts_with("http://") || link.starts_with("https://") || link.starts_with("mailto:") || link.starts_with("file://"))) {
    CE_API_WARN("Application::OpenURL: only http(s), mailto and file links ({})", link);
    return;
  }
  if (fork() == 0) {
    if (fork() == 0) {
      execlp("xdg-open", "xdg-open", link.c_str(), (char *)nullptr);
      _exit(127);
    }
    _exit(0);
  }
  wait(nullptr);
}
static void Application_SetTargetFrameRate(int32_t fps) { Application::Get().SetTargetFrameRate(fps); }
static int32_t Application_GetTargetFrameRate() { return Application::Get().GetTargetFrameRate(); }

#pragma endregion

#pragma region SceneManager

// (The names it hands back live until the next call: copied by the script core straight away.)
static std::string s_SceneNameResult;

static bool SceneManager_LoadSceneByName(const char *name) {
  CE_PROFILE_FUNCTION();
  return name && SceneManager::LoadScene(std::string(name));
}
static bool SceneManager_LoadSceneByIndex(int32_t index) { return SceneManager::LoadSceneAt(index); }
static bool SceneManager_ReloadScene() { return SceneManager::ReloadScene(); }
static bool SceneManager_IsLoading() { return SceneManager::IsLoading(); }
static const char *SceneManager_GetActiveSceneName() {
  s_SceneNameResult = SceneManager::GetActiveSceneName();
  return s_SceneNameResult.c_str();
}
static int32_t SceneManager_GetActiveSceneIndex() { return SceneManager::GetActiveSceneBuildIndex(); }
static int32_t SceneManager_GetSceneCount() { return (int32_t)SceneManager::GetBuildScenes().size(); }
static const char *SceneManager_GetSceneName(int32_t index) {
  s_SceneNameResult = SceneManager::GetSceneName(SceneManager::GetSceneAt(index));
  return s_SceneNameResult.c_str();
}

#pragma endregion

#pragma region Hierarchy

// The entity, or none (no scene, an empty id, or one that's gone): never an assert.
static Entity FindEntity(UUID id) {
  Ref<Scene> scene = ScriptEngine::GetMutable().GetSceneContext();
  return scene && id ? scene->GetEntityByUUID(id) : Entity{};
}

static uint64_t Object_GetParent(UUID id) {
  CE_PROFILE_FUNCTION();
  Entity entity = FindEntity(id);
  return entity && entity.HasComponent<RelationshipComponent>() ? (uint64_t)entity.GetComponent<RelationshipComponent>().Parent : 0;
}

static uint32_t Object_GetChildCount(UUID id) {
  CE_PROFILE_FUNCTION();
  Entity entity = FindEntity(id);
  return entity && entity.HasComponent<RelationshipComponent>() ? (uint32_t)entity.GetComponent<RelationshipComponent>().Children.size() : 0;
}

static uint64_t Object_GetChild(UUID id, uint32_t index) {
  CE_PROFILE_FUNCTION();
  Entity entity = FindEntity(id);
  if (!entity || !entity.HasComponent<RelationshipComponent>())
    return 0;
  const auto &children = entity.GetComponent<RelationshipComponent>().Children;
  return index < children.size() ? (uint64_t)children[index] : 0;
}

// Under `parentID` (0: the scene's root), keeping where it is in the world. Not under itself
// or one of its own children.
static void Object_SetParent(UUID id, UUID parentID) {
  CE_PROFILE_FUNCTION();
  Entity entity = FindEntity(id);
  Entity parent = FindEntity(parentID);
  if (!entity || id == parentID || (parentID && !parent))
    return;
  for (Entity above = parent; above; above = FindEntity(above.GetComponent<RelationshipComponent>().Parent))
    if (above.GetUUID() == id)
      return; // (it would be its own ancestor)
  entity.GetScene()->ReparentEntity(entity, parent);
}

// Every object matching, in `out` up to `capacity` of them. Returns how many match.
template <typename Matches>
static uint32_t CollectEntities(Matches &&matches, uint64_t *out, uint32_t capacity) {
  Ref<Scene> scene = ScriptEngine::GetMutable().GetSceneContext();
  if (!scene)
    return 0;
  uint32_t count = 0;
  for (auto handle : scene->GetAllComponentsWith<IDComponent>()) {
    Entity entity{handle, scene.get()};
    if (!matches(entity))
      continue;
    if (out && count < capacity)
      out[count] = entity.GetUUID();
    ++count;
  }
  return count;
}

static uint32_t Object_FindObjectsByName(const char *name, uint64_t *out, uint32_t capacity) {
  CE_PROFILE_FUNCTION();
  if (!name)
    return 0;
  return CollectEntities(
      [&](Entity e) { return e.HasComponent<NameComponent>() && e.GetComponent<NameComponent>().Name == name; }, out, capacity);
}

static uint32_t Object_FindObjectsWithTag(const char *tag, uint64_t *out, uint32_t capacity) {
  CE_PROFILE_FUNCTION();
  if (!tag)
    return 0;
  return CollectEntities([&](Entity e) { return e.HasComponent<TagComponent>() && e.GetComponent<TagComponent>().Tag == tag; },
                         out, capacity);
}

#pragma endregion

static uint32_t Object_GetRenderLayers(UUID entityID) {
  const Entity &entity = GetEntity(entityID);
  return entity && entity.HasComponent<LayerComponent>() ? entity.GetComponent<LayerComponent>().RenderLayers : 0u;
}
static void SetRenderLayersOf(Entity entity, uint32_t mask, bool children) {
  entity.GetOrAddComponent<LayerComponent>().RenderLayers = mask;
  if (!children)
    return;
  for (UUID child : entity.GetComponent<RelationshipComponent>().Children)
    if (Entity c = entity.GetScene()->GetEntityByUUID(child))
      SetRenderLayersOf(c, mask, true);
}
static void Object_SetRenderLayers(UUID entityID, uint32_t mask, bool children) {
  if (const Entity &entity = GetEntity(entityID))
    SetRenderLayersOf(entity, mask, children);
}

static const char *Object_GetLayer(UUID entityID) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);

  if (!entity.HasComponent<LayerComponent>())
    return "ANON";

  return entity.GetComponent<LayerComponent>().Layer.c_str();
}

static void Object_SetLayer(UUID entityID, const char *value) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);

  if (!entity.HasComponent<LayerComponent>())
    return;

  entity.GetComponent<LayerComponent>().Layer = value ? value : "";
  // (a body takes its new interaction layer)
  if (entity.HasComponent<Rigidbody2DComponent>() || entity.HasComponent<Rigidbody3DComponent>())
    Physics::Get().EnableCollider(entity, true);
}

static const char *Object_GetTag(UUID entityID) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);

  if (!entity.HasComponent<TagComponent>())
    return "ANON";

  return entity.GetComponent<TagComponent>().Tag.c_str();
}

static void Object_SetTag(UUID entityID, const char *value) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);

  if (!entity.HasComponent<TagComponent>())
    return;

  entity.GetComponent<TagComponent>().Tag = value;
}

#pragma endregion

#pragma region Camera

static void Camera_GetSize(UUID entityID, float *outSize) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  auto &cc = entity.GetComponent<CameraComponent>();
  switch (cc.Camera.GetProjectionType()) {
  case SceneCamera::ProjectionType::Perspectice:
    *outSize = 0.0f; // Perspective has no size
    break;
  case SceneCamera::ProjectionType::Orthographic:
    *outSize = cc.Camera.GetOrthographicSize();
    break;
  }
}

static void Camera_SetSize(UUID entityID, float *size) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  auto &cc = entity.GetComponent<CameraComponent>();
  cc.Camera.SetOrthographicSize(*size);
}

static void Camera_GetFOV(UUID entityID, float *outFOV) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  auto &cc = entity.GetComponent<CameraComponent>();
  switch (cc.Camera.GetProjectionType()) {
  case SceneCamera::ProjectionType::Perspectice:
    *outFOV = cc.Camera.GetPerspectiveVerticalFov();
    break;
  case SceneCamera::ProjectionType::Orthographic:
    *outFOV = 0.0f; // Orthographic has no FOV
    break;
  }
}

static void Camera_SetFOV(UUID entityID, float *fov) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  auto &cc = entity.GetComponent<CameraComponent>();
  cc.Camera.SetPerspectiveVerticalFov(*fov);
}

static void Camera_GetNear(UUID entityID, float *outNear) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  auto &cc = entity.GetComponent<CameraComponent>();
  switch (cc.Camera.GetProjectionType()) {
  case SceneCamera::ProjectionType::Perspectice:
    *outNear = cc.Camera.GetPerspectiveNearClip();
    break;
  case SceneCamera::ProjectionType::Orthographic:
    *outNear = cc.Camera.GetOrthographicNearClip();
    break;
  }
}

static void Camera_SetNear(UUID entityID, float *nearClip) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  auto &cc = entity.GetComponent<CameraComponent>();
  switch (cc.Camera.GetProjectionType()) {
  case SceneCamera::ProjectionType::Perspectice:
    cc.Camera.SetPerspectiveNearClip(*nearClip);
    break;
  case SceneCamera::ProjectionType::Orthographic:
    cc.Camera.SetOrthographicNearClip(*nearClip);
    break;
  }
}

static void Camera_GetFar(UUID entityID, float *outFar) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  auto &cc = entity.GetComponent<CameraComponent>();
  switch (cc.Camera.GetProjectionType()) {
  case SceneCamera::ProjectionType::Perspectice:
    *outFar = cc.Camera.GetPerspectiveFarClip();
    break;
  case SceneCamera::ProjectionType::Orthographic:
    *outFar = cc.Camera.GetOrthographicFarClip();
    break;
  }
}

static void Camera_SetFar(UUID entityID, float *farClip) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  auto &cc = entity.GetComponent<CameraComponent>();
  switch (cc.Camera.GetProjectionType()) {
  case SceneCamera::ProjectionType::Perspectice:
    cc.Camera.SetPerspectiveFarClip(*farClip);
    break;
  case SceneCamera::ProjectionType::Orthographic:
    cc.Camera.SetOrthographicFarClip(*farClip);
    break;
  }
}

static void Camera_GetAspect(UUID entityID, float *outAspect) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  auto &cc = entity.GetComponent<CameraComponent>();
  *outAspect = cc.Camera.GetAspectRatio();
}

static void Camera_SetAspect(UUID entityID, float *aspect) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  auto &cc = entity.GetComponent<CameraComponent>();
  cc.Camera.SetAspectRatio(*aspect);
}

static void Camera_SetOrthographic(UUID entityID) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  auto &cc = entity.GetComponent<CameraComponent>();
  cc.Camera.SetProjectionType(SceneCamera::ProjectionType::Orthographic);
}

static void Camera_SetPerspective(UUID entityID) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  auto &cc = entity.GetComponent<CameraComponent>();
  cc.Camera.SetProjectionType(SceneCamera::ProjectionType::Perspectice);
}

static void Camera_GetBackgroundColor(UUID entityID, glm::vec4 *outColor) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  if (entity && entity.HasComponent<CameraComponent>())
    *outColor = entity.GetComponent<CameraComponent>().BackgroundColor;
}

static void Camera_GetCullingMask(UUID entityID, uint32_t *out) {
  const Entity &entity = GetEntity(entityID);
  if (entity && entity.HasComponent<CameraComponent>())
    *out = entity.GetComponent<CameraComponent>().CullingMask;
}
static void Camera_SetCullingMask(UUID entityID, uint32_t *mask) {
  const Entity &entity = GetEntity(entityID);
  if (entity && entity.HasComponent<CameraComponent>())
    entity.GetComponent<CameraComponent>().CullingMask = *mask;
}

static void Camera_SetBackgroundColor(UUID entityID, glm::vec4 *color) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  if (entity && entity.HasComponent<CameraComponent>())
    entity.GetComponent<CameraComponent>().BackgroundColor = *color;
}

#pragma endregion

#pragma region Rigidbody2D

static void Rigidbody2D_ApplyForce(UUID entityID, glm::vec2 *impulse,
                                   glm::vec2 *point, bool wake) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  const glm::vec3 at(*point, 0.0f);
  Physics::Get().ApplyForce(entity, glm::vec3(*impulse, 0.0f), &at, wake);
}
static void Rigidbody2D_ApplyForceToCenter(UUID entityID, glm::vec2 *impulse,
                                           bool wake) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  Physics::Get().ApplyForce(entity, glm::vec3(*impulse, 0.0f), nullptr, wake);
}
static void Rigidbody2D_ApplyLinearImpulse(UUID entityID, glm::vec2 *impulse,
                                           glm::vec2 *point, bool wake) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  const glm::vec3 at(*point, 0.0f);
  Physics::Get().ApplyImpulse(entity, glm::vec3(*impulse, 0.0f), &at, wake);
}
static void Rigidbody2D_ApplyLinearImpulseToCenter(UUID entityID,
                                                   glm::vec2 *impulse,
                                                   bool wake) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  Physics::Get().ApplyImpulse(entity, glm::vec3(*impulse, 0.0f), nullptr, wake);
}

#pragma endregion

#pragma region Physics

// The physics engines: switching while running, and engines written in scripts.
static bool Physics_RegisterEngine(const char *name, void *backend) {
  CE_PROFILE_FUNCTION();
  return name && PhysicsBackends::Register(name, static_cast<CatPhysics::Backend *>(backend));
}
static void Physics_UnregisterEngine(const char *name) {
  CE_PROFILE_FUNCTION();
  if (!name)
    return;
  // (a world running on it moves to the project's engine first)
  for (CatPhysics::Dimension d : {CatPhysics::Dimension::Two, CatPhysics::Dimension::Three})
    if (Physics::Get().GetBackend(d) == name) {
      const PhysicsSettings &settings = Project::GetConfig().Physics;
      Physics::Get().SwitchBackend(d, d == CatPhysics::Dimension::Two ? settings.Backend2D : settings.Backend3D);
    }
  PhysicsBackends::Unregister(name);
}
static bool Physics_SetEngine(int32_t dimension, const char *name) {
  CE_PROFILE_FUNCTION();
  return name && Physics::Get().SwitchBackend(dimension == 2 ? CatPhysics::Dimension::Two : CatPhysics::Dimension::Three, name);
}
static const char *Physics_GetEngine(int32_t dimension) {
  CE_PROFILE_FUNCTION();
  return Physics::Get().GetBackend(dimension == 2 ? CatPhysics::Dimension::Two : CatPhysics::Dimension::Three).c_str();
}
static void Physics_SetGravity(int32_t dimension, glm::vec3 *gravity) {
  CE_PROFILE_FUNCTION();
  Physics::Get().SetGravity(dimension == 2 ? CatPhysics::Dimension::Two : CatPhysics::Dimension::Three, *gravity);
}
static void Physics_GetGravity(int32_t dimension, glm::vec3 *outGravity) {
  CE_PROFILE_FUNCTION();
  *outGravity = Physics::Get().GetGravity(dimension == 2 ? CatPhysics::Dimension::Two : CatPhysics::Dimension::Three);
}
static bool Physics_RayCast(int32_t dimension, glm::vec3 *from, glm::vec3 *to, uint64_t *outEntity, glm::vec3 *outPoint,
                            glm::vec3 *outNormal) {
  CE_PROFILE_FUNCTION();
  UUID entity = 0;
  glm::vec3 point(0.0f), normal(0.0f);
  const bool hit = Physics::Get().RayCast(dimension == 2 ? CatPhysics::Dimension::Two : CatPhysics::Dimension::Three, *from, *to,
                                          entity, point, normal);
  *outEntity = hit ? (uint64_t)entity : 0;
  *outPoint = point;
  *outNormal = normal;
  return hit;
}

// Shape queries (API 19). A hit as scripts lay it out (Physics.h's ShapeHit).
struct ScriptShapeHit {
  uint64_t Entity;
  float Point[3], Normal[3];
  float Distance;
};
static ScriptShapeHit ToScriptHit(const PhysicsQueries::Hit &h) {
  return {(uint64_t)h.Entity, {h.Point.x, h.Point.y, h.Point.z}, {h.Normal.x, h.Normal.y, h.Normal.z}, h.Distance};
}
static int32_t Physics_LayerIndex(const char *name) {
  return name && Project::GetActive() ? Project::GetConfig().Layers.InteractionIndex(name) : -1;
}
static int32_t Physics_Overlap(glm::vec3 *a, glm::vec3 *b, float radius, uint64_t ignore, bool triggers, uint32_t layers, void *out,
                               int32_t capacity) {
  CE_PROFILE_FUNCTION();
  Ref<Scene> scene = ScriptEngine::GetMutable().GetSceneContext();
  if (!scene || !a || !b)
    return 0;
  const auto hits = PhysicsQueries::Overlap(*scene, *a, *b, radius, {ignore, {}, triggers, layers});
  auto *dst = static_cast<ScriptShapeHit *>(out);
  for (int32_t i = 0; dst && i < capacity && i < (int32_t)hits.size(); ++i)
    dst[i] = ToScriptHit(hits[i]);
  return (int32_t)hits.size();
}
static bool Physics_SphereCast(glm::vec3 *from, glm::vec3 *to, float radius, uint64_t ignore, bool triggers, uint32_t layers,
                               void *out) {
  CE_PROFILE_FUNCTION();
  Ref<Scene> scene = ScriptEngine::GetMutable().GetSceneContext();
  PhysicsQueries::Hit hit;
  if (!scene || !from || !to || !PhysicsQueries::SphereCast(*scene, *from, *to, radius, {ignore, {}, triggers, layers}, hit))
    return false;
  if (out)
    *static_cast<ScriptShapeHit *>(out) = ToScriptHit(hit);
  return true;
}

#pragma endregion

#pragma region Rigidbody3D

static void Rigidbody3D_ApplyForce(UUID entityID, glm::vec3 *force, glm::vec3 *point, bool wake) {
  CE_PROFILE_FUNCTION();
  Physics::Get().ApplyForce(GetEntity(entityID), *force, point, wake);
}
static void Rigidbody3D_ApplyImpulse(UUID entityID, glm::vec3 *impulse, glm::vec3 *point, bool wake) {
  CE_PROFILE_FUNCTION();
  Physics::Get().ApplyImpulse(GetEntity(entityID), *impulse, point, wake);
}
static void Rigidbody3D_ApplyTorque(UUID entityID, glm::vec3 *torque, bool wake) {
  CE_PROFILE_FUNCTION();
  Physics::Get().ApplyTorque(GetEntity(entityID), *torque, wake);
}
static void Rigidbody3D_SetVelocity(UUID entityID, glm::vec3 *linear, glm::vec3 *angular) {
  CE_PROFILE_FUNCTION();
  Physics::Get().SetVelocity(GetEntity(entityID), *linear, *angular);
}
static void Rigidbody3D_GetVelocity(UUID entityID, glm::vec3 *outLinear, glm::vec3 *outAngular) {
  CE_PROFILE_FUNCTION();
  CatPhysics::BodyState state;
  if (Physics::Get().GetState(GetEntity(entityID), state)) {
    *outLinear = {state.LinearVelocity.x, state.LinearVelocity.y, state.LinearVelocity.z};
    *outAngular = {state.AngularVelocity.x, state.AngularVelocity.y, state.AngularVelocity.z};
  } else {
    *outLinear = *outAngular = glm::vec3(0.0f);
  }
}

#pragma endregion

#pragma region Collider3D

// The 3D colliders' properties: a change while playing rebuilds the body (RuntimeDirty).
#define CE_COLLIDER3D_PROPERTY(Comp, Field, Type)                                                                         \
  static void Comp##_Get##Field(UUID entityID, Type *out) {                                                              \
    const Entity &entity = GetEntity(entityID);                                                                          \
    if (entity.HasComponent<Comp##Component>())                                                                         \
      *out = entity.GetComponent<Comp##Component>().Field;                                                               \
  }                                                                                                                      \
  static void Comp##_Set##Field(UUID entityID, Type *value) {                                                            \
    const Entity &entity = GetEntity(entityID);                                                                          \
    if (!entity.HasComponent<Comp##Component>())                                                                        \
      return;                                                                                                            \
    auto &component = entity.GetComponent<Comp##Component>();                                                           \
    component.Field = *value;                                                                                            \
    component.RuntimeDirty = true;                                                                                       \
  }
CE_COLLIDER3D_PROPERTY(BoxCollider3D, Size, glm::vec3)
CE_COLLIDER3D_PROPERTY(BoxCollider3D, Rotation, glm::vec3)
CE_COLLIDER3D_PROPERTY(BoxCollider3D, Offset, glm::vec3)
CE_COLLIDER3D_PROPERTY(BoxCollider3D, IsTrigger, bool)
CE_COLLIDER3D_PROPERTY(BoxCollider3D, Density, float)
CE_COLLIDER3D_PROPERTY(BoxCollider3D, Friction, float)
CE_COLLIDER3D_PROPERTY(BoxCollider3D, Restitution, float)
CE_COLLIDER3D_PROPERTY(SphereCollider3D, Radius, float)
CE_COLLIDER3D_PROPERTY(SphereCollider3D, Offset, glm::vec3)
CE_COLLIDER3D_PROPERTY(SphereCollider3D, IsTrigger, bool)
CE_COLLIDER3D_PROPERTY(SphereCollider3D, Density, float)
CE_COLLIDER3D_PROPERTY(SphereCollider3D, Friction, float)
CE_COLLIDER3D_PROPERTY(SphereCollider3D, Restitution, float)
CE_COLLIDER3D_PROPERTY(CapsuleCollider3D, Radius, float)
CE_COLLIDER3D_PROPERTY(CapsuleCollider3D, HalfHeight, float)
CE_COLLIDER3D_PROPERTY(CapsuleCollider3D, Offset, glm::vec3)
CE_COLLIDER3D_PROPERTY(CapsuleCollider3D, IsTrigger, bool)
CE_COLLIDER3D_PROPERTY(CapsuleCollider3D, Density, float)
CE_COLLIDER3D_PROPERTY(CapsuleCollider3D, Friction, float)
CE_COLLIDER3D_PROPERTY(CapsuleCollider3D, Restitution, float)
CE_COLLIDER3D_PROPERTY(MeshCollider3D, Convex, bool)
CE_COLLIDER3D_PROPERTY(MeshCollider3D, Offset, glm::vec3)
CE_COLLIDER3D_PROPERTY(MeshCollider3D, IsTrigger, bool)
CE_COLLIDER3D_PROPERTY(MeshCollider3D, Density, float)
CE_COLLIDER3D_PROPERTY(MeshCollider3D, Friction, float)
CE_COLLIDER3D_PROPERTY(MeshCollider3D, Restitution, float)
#undef CE_COLLIDER3D_PROPERTY

#pragma endregion

#pragma region BoxCollider2D

static void BoxCollider2D_GetOffset(UUID entityID, glm::vec2 *outOffset) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  *outOffset = entity.GetComponent<BoxCollider2DComponent>().Offset;
}

static void BoxCollider2D_SetOffset(UUID entityID, glm::vec2 *offset) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  auto &collider = entity.GetComponent<BoxCollider2DComponent>();
  collider.Offset = *offset;

  collider.RuntimeDirty = true; // (the body is rebuilt with it before the next step)
}

static void BoxCollider2D_GetSize(UUID entityID, glm::vec2 *outSize) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  *outSize = entity.GetComponent<BoxCollider2DComponent>().Size;
}

static void BoxCollider2D_SetSize(UUID entityID, glm::vec2 *size) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  auto &collider = entity.GetComponent<BoxCollider2DComponent>();
  collider.Size = *size;

  collider.RuntimeDirty = true; // (the body is rebuilt with it before the next step)
}

static void BoxCollider2D_GetRotation(UUID entityID, float *outRotation) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  *outRotation = entity.GetComponent<BoxCollider2DComponent>().Rotation;
}

static void BoxCollider2D_SetRotation(UUID entityID, float *rotation) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  auto &collider = entity.GetComponent<BoxCollider2DComponent>();
  collider.Rotation = *rotation;

  collider.RuntimeDirty = true; // (the body is rebuilt with it before the next step)
}

static void BoxCollider2D_GetDensity(UUID entityID, float *outDensity) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  *outDensity = entity.GetComponent<BoxCollider2DComponent>().Density;
}

static void BoxCollider2D_SetDensity(UUID entityID, float *density) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  auto &collider = entity.GetComponent<BoxCollider2DComponent>();
  collider.Density = *density;

  collider.RuntimeDirty = true; // (the body is rebuilt with it before the next step)
}

static void BoxCollider2D_GetFriction(UUID entityID, float *outFriction) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  *outFriction = entity.GetComponent<BoxCollider2DComponent>().Friction;
}

static void BoxCollider2D_SetFriction(UUID entityID, float *friction) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  auto &collider = entity.GetComponent<BoxCollider2DComponent>();
  collider.Friction = *friction;

  collider.RuntimeDirty = true; // (the body is rebuilt with it before the next step)
}

// --- Restitution ---
static void BoxCollider2D_GetRestitution(UUID entityID, float *outRestitution) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  *outRestitution = entity.GetComponent<BoxCollider2DComponent>().Restitution;
}

static void BoxCollider2D_SetRestitution(UUID entityID, float *restitution) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  auto &collider = entity.GetComponent<BoxCollider2DComponent>();
  collider.Restitution = *restitution;

  collider.RuntimeDirty = true; // (the body is rebuilt with it before the next step)
}

// --- RestitutionThreshold ---
static void BoxCollider2D_GetRestitutionThreshold(UUID entityID,
                                                  float *outThreshold) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  *outThreshold =
      entity.GetComponent<BoxCollider2DComponent>().RestitutionThreshold;
}

static void BoxCollider2D_SetRestitutionThreshold(UUID entityID,
                                                  float *threshold) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  auto &collider = entity.GetComponent<BoxCollider2DComponent>();
  collider.RestitutionThreshold = *threshold;

  collider.RuntimeDirty = true; // (the body is rebuilt with it before the next step)
}

#pragma endregion

#pragma region CircleCollider2D

static void CircleCollider2D_GetOffset(UUID entityID, glm::vec2 *outOffset) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  *outOffset = entity.GetComponent<CircleCollider2DComponent>().Offset;
}

static void CircleCollider2D_SetOffset(UUID entityID, glm::vec2 *offset) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  auto &collider = entity.GetComponent<CircleCollider2DComponent>();
  collider.Offset = *offset;

  collider.RuntimeDirty = true; // (the body is rebuilt with it before the next step)
}

static void CircleCollider2D_GetRadius(UUID entityID, float *outRadius) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  *outRadius = entity.GetComponent<CircleCollider2DComponent>().Radius;
}

static void CircleCollider2D_SetRadius(UUID entityID, float *radius) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  auto &collider = entity.GetComponent<CircleCollider2DComponent>();
  collider.Radius = *radius;

  collider.RuntimeDirty = true; // (the body is rebuilt with it before the next step)
}

static void CircleCollider2D_GetDensity(UUID entityID, float *outDensity) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  *outDensity = entity.GetComponent<CircleCollider2DComponent>().Density;
}

static void CircleCollider2D_SetDensity(UUID entityID, float *density) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  auto &collider = entity.GetComponent<CircleCollider2DComponent>();
  collider.Density = *density;

  collider.RuntimeDirty = true; // (the body is rebuilt with it before the next step)
}

static void CircleCollider2D_GetFriction(UUID entityID, float *outFriction) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  *outFriction = entity.GetComponent<CircleCollider2DComponent>().Friction;
}

static void CircleCollider2D_SetFriction(UUID entityID, float *friction) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  auto &collider = entity.GetComponent<CircleCollider2DComponent>();
  collider.Friction = *friction;

  collider.RuntimeDirty = true; // (the body is rebuilt with it before the next step)
}

static void CircleCollider2D_GetRestitution(UUID entityID, float *outRestitution) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  *outRestitution = entity.GetComponent<CircleCollider2DComponent>().Restitution;
}

static void CircleCollider2D_SetRestitution(UUID entityID, float *restitution) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  auto &collider = entity.GetComponent<CircleCollider2DComponent>();
  collider.Restitution = *restitution;

  collider.RuntimeDirty = true; // (the body is rebuilt with it before the next step)
}

static void CircleCollider2D_GetRestitutionThreshold(UUID entityID, float *outThreshold) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  *outThreshold = entity.GetComponent<CircleCollider2DComponent>().RestitutionThreshold;
}

static void CircleCollider2D_SetRestitutionThreshold(UUID entityID, float *threshold) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  auto &collider = entity.GetComponent<CircleCollider2DComponent>();
  collider.RestitutionThreshold = *threshold;

  collider.RuntimeDirty = true; // (the body is rebuilt with it before the next step)
}

#pragma endregion

#pragma region Transform

static void Transform_GetPosition(UUID entityID, glm::vec3 *outPosition) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  *outPosition = entity.GetComponent<TransformComponent>().WorldPosition;
}

static void Transform_SetPosition(UUID entityID, glm::vec3 *position) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  auto &transform = entity.GetComponent<TransformComponent>();

  // 1. Build a target world matrix using the new position,
  // while preserving the entity's current world rotation and scale.
  glm::mat4 targetWorldMatrix =
      glm::translate(glm::mat4(1.0), *position) *
      glm::toMat4(glm::quat(transform.WorldRotation)) *
      glm::scale(glm::mat4(1.0), transform.WorldScale);

  // 2. Get parent's world transform matrix (identity if no parent)
  glm::mat4 parentWorldMatrix = glm::mat4(1.0f);
  if (entity.HasComponent<RelationshipComponent>()) {
    UUID parentID = entity.GetComponent<RelationshipComponent>().Parent;
    if (parentID != 0) {
      Entity parent = GetEntity(parentID);
      if (parent) {
        parentWorldMatrix = parent.GetWorldTransform();
      }
    }
  }

  // 3. Convert target world matrix to local space: Local = Inverse(ParentWorld)
  // * TargetWorld
  glm::mat4 localMatrix = glm::inverse(parentWorldMatrix) * targetWorldMatrix;

  // 4. Decompose the local matrix to update the local position component
  glm::vec3 localTranslation, localRotation, localScale;
  Math::DecomposeTransform(localMatrix, localTranslation, localRotation,
                           localScale);

  transform.LocalPosition = localTranslation;
}

static void Transform_GetRotation(UUID entityID, glm::vec3 *outRotation) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  *outRotation = entity.GetComponent<TransformComponent>().WorldRotation;
}

static void Transform_SetRotation(UUID entityID, glm::vec3 *rotation) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  auto &transform = entity.GetComponent<TransformComponent>();

  // 1. Build target world matrix with new rotation, preserving world position &
  // scale
  glm::mat4 targetWorldMatrix =
      glm::translate(glm::mat4(1.0f), transform.WorldPosition) *
      glm::toMat4(glm::quat(*rotation)) *
      glm::scale(glm::mat4(1.0f), transform.WorldScale);

  // 2. Get parent world matrix
  glm::mat4 parentWorldMatrix = glm::mat4(1.0f);
  if (entity.HasComponent<RelationshipComponent>()) {
    UUID parentID = entity.GetComponent<RelationshipComponent>().Parent;
    if (parentID != 0) {
      Entity parent = GetEntity(parentID);
      if (parent) {
        parentWorldMatrix = parent.GetWorldTransform();
      }
    }
  }

  // 3. Transform to local space and decompose
  glm::mat4 localMatrix = glm::inverse(parentWorldMatrix) * targetWorldMatrix;

  glm::vec3 localTranslation, localRotation, localScale;
  Math::DecomposeTransform(localMatrix, localTranslation, localRotation,
                           localScale);

  transform.LocalRotation = localRotation; // (radians, as LocalRotation is everywhere)
}

static void Transform_GetScale(UUID entityID, glm::vec3 *outScale) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  *outScale = entity.GetComponent<TransformComponent>().WorldScale;
}

static void Transform_SetScale(UUID entityID, glm::vec3 *scale) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  auto &transform = entity.GetComponent<TransformComponent>();

  // 1. Build target world matrix with new scale, preserving world position &
  // rotation
  glm::mat4 targetWorldMatrix =
      glm::translate(glm::mat4(1.0f), transform.WorldPosition) *
      glm::toMat4(glm::quat(transform.WorldRotation)) *
      glm::scale(glm::mat4(1.0f), *scale);

  // 2. Get parent world matrix
  glm::mat4 parentWorldMatrix = glm::mat4(1.0f);
  if (entity.HasComponent<RelationshipComponent>()) {
    UUID parentID = entity.GetComponent<RelationshipComponent>().Parent;
    if (parentID != 0) {
      Entity parent = GetEntity(parentID);
      if (parent) {
        parentWorldMatrix = parent.GetWorldTransform();
      }
    }
  }

  // 3. Transform to local space and decompose
  glm::mat4 localMatrix = glm::inverse(parentWorldMatrix) * targetWorldMatrix;

  glm::vec3 localTranslation, localRotation, localScale;
  Math::DecomposeTransform(localMatrix, localTranslation, localRotation,
                           localScale);

  transform.LocalScale = localScale;
}

static void Transform_GetLocalPosition(UUID entityID, glm::vec3 *outPosition) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  *outPosition = entity.GetComponent<TransformComponent>().LocalPosition;
}

static void Transform_SetLocalPosition(UUID entityID, glm::vec3 *position) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);

  entity.GetComponent<TransformComponent>().LocalPosition = *position;
}

static void Transform_GetLocalRotation(UUID entityID, glm::vec3 *outRotation) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  *outRotation = entity.GetComponent<TransformComponent>().LocalRotation;
}

static void Transform_SetLocalRotation(UUID entityID, glm::vec3 *rotation) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);

  entity.GetComponent<TransformComponent>().LocalRotation = *rotation;
}

static void Transform_GetLocalScale(UUID entityID, glm::vec3 *outScale) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  *outScale = entity.GetComponent<TransformComponent>().LocalScale;
}

static void Transform_SetLocalScale(UUID entityID, glm::vec3 *scale) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);

  entity.GetComponent<TransformComponent>().LocalScale = *scale;
}

#pragma endregion

#pragma region MeshRenderer

static MeshRendererComponent *MeshRendererOf(UUID id) {
  Entity e = GetEntity(id);
  return e && e.HasComponent<MeshRendererComponent>() ? &e.GetComponent<MeshRendererComponent>() : nullptr;
}
static void MeshRenderer_GetActive(UUID id, bool *out) {
  const MeshRendererComponent *m = MeshRendererOf(id);
  *out = m && m->Active;
}
static void MeshRenderer_SetActive(UUID id, bool *active) {
  if (MeshRendererComponent *m = MeshRendererOf(id))
    m->Active = *active;
}
static void MeshRenderer_GetMesh(UUID id, uint64_t *out) {
  const MeshRendererComponent *m = MeshRendererOf(id);
  *out = m ? (uint64_t)m->Mesh : 0;
}
static void MeshRenderer_SetMesh(UUID id, uint64_t *mesh) {
  if (MeshRendererComponent *m = MeshRendererOf(id))
    m->Mesh = *mesh;
}
static uint64_t MeshRenderer_GetMaterial(UUID id, int32_t submesh) {
  const MeshRendererComponent *m = MeshRendererOf(id);
  return m && submesh >= 0 && submesh < (int32_t)m->Materials.size() ? (uint64_t)m->Materials[submesh] : 0;
}
static void MeshRenderer_SetMaterial(UUID id, int32_t submesh, uint64_t material) {
  MeshRendererComponent *m = MeshRendererOf(id);
  if (!m || submesh < 0 || submesh > 255)
    return;
  if (submesh >= (int32_t)m->Materials.size())
    m->Materials.resize(submesh + 1, 0);
  m->Materials[submesh] = material;
}
static int32_t MeshRenderer_GetMaterialCount(UUID id) {
  const MeshRendererComponent *m = MeshRendererOf(id);
  return m ? (int32_t)m->Materials.size() : 0;
}
static void MeshRenderer_GetLod(UUID id, int32_t *out) {
  const MeshRendererComponent *m = MeshRendererOf(id);
  *out = m ? (int32_t)m->Lod : 0;
}
static void MeshRenderer_SetLod(UUID id, int32_t *lod) {
  if (MeshRendererComponent *m = MeshRendererOf(id))
    m->Lod = (uint32_t)std::clamp(*lod, 0, (int32_t)Mesh::kMaxLods - 1);
}
static void MeshRenderer_GetCastShadows(UUID id, bool *out) {
  const MeshRendererComponent *m = MeshRendererOf(id);
  *out = m && m->CastShadows;
}
static void MeshRenderer_SetCastShadows(UUID id, bool *cast) {
  if (MeshRendererComponent *m = MeshRendererOf(id))
    m->CastShadows = *cast;
}
static void MeshRenderer_GetCulled(UUID id, bool *out) {
  const MeshRendererComponent *m = MeshRendererOf(id);
  *out = m && m->Culled;
}
static void MeshRenderer_SetCulled(UUID id, bool *culled) {
  if (MeshRendererComponent *m = MeshRendererOf(id))
    m->Culled = *culled;
}
static int32_t MeshRenderer_GetLodCount(UUID id) {
  const MeshRendererComponent *m = MeshRendererOf(id);
  Ref<Mesh> mesh = m ? MeshLibrary::Get(m->Mesh) : nullptr;
  return mesh ? (int32_t)mesh->GetLodCount() : 0;
}
// The world-space box around its mesh (its bounds through the object's world transform).
static bool MeshRenderer_GetBounds(UUID id, glm::vec3 *outMin, glm::vec3 *outMax) {
  const MeshRendererComponent *m = MeshRendererOf(id);
  Ref<Mesh> mesh = m ? MeshLibrary::Get(m->Mesh) : nullptr;
  if (!mesh || !outMin || !outMax)
    return false;
  const glm::mat4 world = ScriptEngine::GetMutable().GetSceneContext()->GetEntityByUUID(id).GetWorldTransform();
  const glm::vec3 a = mesh->GetBoundsMin(), b = mesh->GetBoundsMax();
  glm::vec3 lo(std::numeric_limits<float>::max()), hi(-std::numeric_limits<float>::max());
  for (int c = 0; c < 8; ++c) {
    const glm::vec3 p = glm::vec3(world * glm::vec4(c & 1 ? b.x : a.x, c & 2 ? b.y : a.y, c & 4 ? b.z : a.z, 1.0f));
    lo = glm::min(lo, p);
    hi = glm::max(hi, p);
  }
  *outMin = lo;
  *outMax = hi;
  return true;
}

#pragma endregion

#pragma region Sprite

static void SpriteRenderer_GetColor(UUID entityID, glm::vec4 *outColor) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  *outColor = entity.GetComponent<SpriteRendererComponent>().Color;
}

static void SpriteRenderer_SetColor(UUID entityID, glm::vec4 *color) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  entity.GetComponent<SpriteRendererComponent>().Color = *color;
}

static void SpriteRenderer_GetTextureID(UUID entityID, uint64_t *outTextureID) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  *outTextureID = entity.GetComponent<SpriteRendererComponent>().Texture.uuid();
}

static void SpriteRenderer_SetTextureID(UUID entityID, uint64_t *textureID) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  entity.GetComponent<SpriteRendererComponent>().Texture = *textureID;
}

#pragma endregion

#pragma region CircleRenderer

static void CircleRenderer_GetColor(UUID entityID, glm::vec4 *outColor) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  *outColor = entity.GetComponent<CircleRendererComponent>().Color;
}

static void CircleRenderer_SetColor(UUID entityID, glm::vec4 *color) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  entity.GetComponent<CircleRendererComponent>().Color = *color;
}

static void CircleRenderer_GetThickness(UUID entityID, float *outThickness) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  *outThickness = entity.GetComponent<CircleRendererComponent>().Thickness;
}

static void CircleRenderer_SetThickness(UUID entityID, float *thickness) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  entity.GetComponent<CircleRendererComponent>().Thickness = *thickness;
}

static void CircleRenderer_GetFade(UUID entityID, float *outFade) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  *outFade = entity.GetComponent<CircleRendererComponent>().Fade;
}

static void CircleRenderer_SetFade(UUID entityID, float *fade) {
  CE_PROFILE_FUNCTION();
  const Entity &entity = GetEntity(entityID);
  entity.GetComponent<CircleRendererComponent>().Fade = *fade;
}

#pragma endregion

#pragma region Editor Commands

// 1 trace, 2 log, 3 warning, 4 error, 5 critical: to the Console panel, or the log without one.
static void Editor_ConsoleLog(int logLevel, const char *message) {
  CE_PROFILE_FUNCTION();
  const auto level = logLevel >= 1 && logLevel <= 5 ? (ScriptConsole::Level)logLevel : ScriptConsole::Level::Log;
  ScriptConsole::Write(level, message ? message : "");
}

#pragma endregion

#pragma region Network

static bool Network_StartServer(uint16_t port, uint32_t maxClients) { return Network::StartServer(port, maxClients); }
static bool Network_Connect(const char *address) { return address && Network::Connect(address); }
static void Network_Stop() { Network::Stop(); }
static int32_t Network_GetMode() { return (int32_t)Network::GetMode(); }
static bool Network_IsConnected() { return Network::IsConnected(); }
static uint32_t Network_GetLocalClientID() { return Network::GetLocalClientID(); }
// Up to `capacity` client IDs into `out`; returns how many there are.
static int32_t Network_GetClients(uint32_t *out, int32_t capacity) {
  const std::vector<uint32_t> clients = Network::GetClients();
  for (int32_t i = 0; i < capacity && i < (int32_t)clients.size(); ++i)
    out[i] = clients[i];
  return (int32_t)clients.size();
}
static void Network_Disconnect(uint32_t client) { Network::Disconnect(client); }
static void Network_SetTickRate(int32_t rate) { Network::SetTickRate(rate); }
static int32_t Network_GetTickRate() { return Network::GetTickRate(); }
// (The event / message handed out stays here until the next call: scripts copy it.)
static Network::Event s_NetworkEvent;
static bool Network_PollEvent(int32_t *type, uint32_t *client, const char **reason) {
  if (!Network::PollEvent(s_NetworkEvent))
    return false;
  *type = (int32_t)s_NetworkEvent.Type;
  *client = s_NetworkEvent.Client;
  *reason = s_NetworkEvent.Reason.c_str();
  return true;
}
static bool Network_Send(uint32_t to, const char *name, const void *data, uint64_t size, bool reliable) {
  return name && Network::Send(to, name, data, (size_t)size, reliable);
}
static bool Network_SendToAll(const char *name, const void *data, uint64_t size, bool reliable, uint32_t except) {
  return name && Network::SendToAll(name, data, (size_t)size, reliable, except);
}
static Network::Message s_NetworkMessage;
static bool Network_Receive(uint32_t *sender, const char **name, const void **data, uint64_t *size) {
  if (!Network::Receive(s_NetworkMessage))
    return false;
  *sender = s_NetworkMessage.Sender;
  *name = s_NetworkMessage.Name.c_str();
  *data = s_NetworkMessage.Data.data();
  *size = s_NetworkMessage.Data.size();
  return true;
}
// (The script core's Vector3: three floats, like glm::vec3.)
static uint64_t Network_Spawn(uint64_t prefab, glm::vec3 *position, glm::vec3 *rotation, uint32_t owner) {
  return Network::Spawn(prefab, position ? *position : glm::vec3(0.0f), rotation ? *rotation : glm::vec3(0.0f), owner);
}
static void Network_SetOwner(uint64_t object, uint32_t owner) { Network::SetOwner(object, owner); }
static uint32_t Network_GetOwner(uint64_t object) { return Network::GetOwner(object); }
static bool Network_HasAuthority(uint64_t object) { return Network::HasAuthority(object); }
static uint64_t Network_GetNetworkID(uint64_t object) { return Network::GetNetworkID(object); }
static uint64_t Network_FindByNetworkID(uint64_t id) { return Network::FindByNetworkID(id); }
static void WriteNetworkStats(const Network::Stats &stats, float *out) {
  out[0] = (float)stats.PingMs;
  out[1] = stats.InBytesPerSecond;
  out[2] = stats.OutBytesPerSecond;
  out[3] = stats.Quality;
  out[4] = (float)stats.Clients;
  out[5] = (float)stats.Objects;
}
static void Network_GetStats(float *out) { WriteNetworkStats(Network::GetStats(), out); }
static void Network_GetClientStats(uint32_t client, float *out) { WriteNetworkStats(Network::GetClientStats(client), out); }
static void Network_SetStatsOverlay(bool visible) { Network::SetStatsOverlay(visible); }
static bool Network_IsStatsOverlayVisible() { return Network::IsStatsOverlayVisible(); }
static bool Network_IsControlling(uint64_t object) { return Network::IsControlling(object); }
static bool Network_RequestOwnership(uint64_t object, bool take) {
  if (take)
    return Network::RequestOwnership(object);
  Network::ReleaseOwnership(object);
  return true;
}
static bool Network_SendInput(uint64_t object, const void *data, uint64_t size, float deltaTime) {
  return Network::SendInput(object, data, (size_t)size, deltaTime);
}
static Network::Input s_NetworkInput;           // (what the last ReceiveInput's pointers point into)
static Network::Correction s_NetworkCorrection; // (the last PollCorrection's)
static bool Network_ReceiveInput(uint32_t *sender, uint64_t *object, uint32_t *sequence, float *deltaTime, const void **data,
                                 uint64_t *size) {
  if (!Network::ReceiveInput(s_NetworkInput))
    return false;
  *sender = s_NetworkInput.Sender;
  *object = s_NetworkInput.Object;
  *sequence = s_NetworkInput.Sequence;
  *deltaTime = s_NetworkInput.DeltaTime;
  *data = s_NetworkInput.Data.data();
  *size = s_NetworkInput.Data.size();
  return true;
}
static bool Network_PollCorrection(uint64_t *object, uint32_t *acknowledged, int32_t *pending) {
  if (!Network::PollCorrection(s_NetworkCorrection))
    return false;
  *object = s_NetworkCorrection.Object;
  *acknowledged = s_NetworkCorrection.Acknowledged;
  *pending = (int32_t)s_NetworkCorrection.Pending.size();
  return true;
}
static bool Network_GetCorrectionInput(int32_t index, uint32_t *sequence, float *deltaTime, const void **data, uint64_t *size) {
  if (index < 0 || index >= (int32_t)s_NetworkCorrection.Pending.size())
    return false;
  const Network::Input &in = s_NetworkCorrection.Pending[index];
  *sequence = in.Sequence;
  *deltaTime = in.DeltaTime;
  *data = in.Data.data();
  *size = in.Data.size();
  return true;
}

#pragma endregion

#pragma region Scene

static void Scene_InstantiatePrefab(AssetHandle assetID, UUID *outParent) {
  CE_PROFILE_FUNCTION();
  *outParent = 0;
  auto scene = ScriptEngine::GetMutable().GetSceneContext();
  if (!scene)
    return;
  // An asset that isn't a loadable prefab gives no entity: report 0 instead of crashing.
  if (Entity instance = scene->InstantiatePrefab(assetID))
    *outParent = instance.GetUUID();
}

// Up to `capacity` objects that have the script (its typeid name), into `out`; returns how many
// there are in all (so the caller can ask again with more room).
static int32_t Scene_FindObjectsWithScript(const char *scriptName, uint64_t *out, int32_t capacity) {
  CE_PROFILE_FUNCTION();
  Ref<Scene> scene = ScriptEngine::GetMutable().GetSceneContext();
  if (!scene || !scriptName)
    return 0;
  const std::string className = GetCleanClassName(scriptName);
  int32_t count = 0;
  for (auto id : scene->GetAllComponentsWith<ScriptComponentContainer>()) {
    Entity e{id, scene.get()};
    for (const ScriptComponent &sc : e.GetComponent<ScriptComponentContainer>().Scripts)
      if (sc.ClassName == className) {
        if (out && count < capacity)
          out[count] = e.GetUUID();
        ++count;
        break;
      }
  }
  return count;
}

static void Scene_DestroyObject(UUID objectID) {
  CE_PROFILE_FUNCTION();
  auto scene = ScriptEngine::GetMutable().GetSceneContext();
  Entity e = GetEntity(objectID);
  scene->DeleteEntity(e);
}

#pragma endregion

template <typename... Component> static void RegisterComponent() {
CE_PROFILE_FUNCTION();

  (
      []() {
        const char *typeName = ComponentToString<Component>();
        // (every component scripts can name needs one: REGISTER_COMPONENT_TYPE in Components.cpp)
        CE_API_CHECK(std::string_view(typeName) != "NULL", "A component has no registered name (Components.cpp)");

        std::string name(typeName);
        name = name.substr(0, name.length() - strlen("Component"));

        s_EntityHasComponentFuncs[name] = [](Entity entity) {
          return entity.HasComponent<Component>();
        };
      }(),
      ...);
}

template <typename... Component>
static void RegisterComponent(ComponentGroup<Component...>) {
  CE_PROFILE_FUNCTION();
  RegisterComponent<Component...>();
}

void ScriptGlue::RegisterComponents() {
  CE_PROFILE_FUNCTION();
  s_EntityHasComponentFuncs.clear();
  RegisterComponent(AllComponents{});
  // Scripts call it Button (the engine's name is ButtonVisual).
  s_EntityHasComponentFuncs["Button"] = [](Entity entity) { return entity.HasComponent<ButtonVisualComponent>(); };
}

void ScriptGlue::RegisterFunctions() {
  CE_PROFILE_FUNCTION();
  CE_ADD_INTERNAL_CALL(Input_IsKeyPressed);
  CE_ADD_INTERNAL_CALL(Input_IsKeyReleased);
  CE_ADD_INTERNAL_CALL(Input_IsMouseButtonPressed);
  CE_ADD_INTERNAL_CALL(Input_IsMouseButtonReleased);
  CE_ADD_INTERNAL_CALL(Input_GetMousePosition);
  CE_ADD_INTERNAL_CALL(Input_GetMouseDelta);
  CE_ADD_INTERNAL_CALL(Input_SetCursorLocked);
  CE_ADD_INTERNAL_CALL(Input_IsCursorLocked);
  CE_ADD_INTERNAL_CALL(Input_SetCursorVisible);
  CE_ADD_INTERNAL_CALL(Input_IsCursorVisible);

#pragma region Object

  CE_ADD_INTERNAL_CALL(Object_HasComponent);
  CE_ADD_INTERNAL_CALL(Object_HasScript);
  CE_ADD_INTERNAL_CALL(Object_GetScript);
  CE_ADD_INTERNAL_CALL(Object_FindObjectByName);
  CE_ADD_INTERNAL_CALL(AudioSource_Play);
  CE_ADD_INTERNAL_CALL(AudioSource_Pause);
  CE_ADD_INTERNAL_CALL(AudioSource_Stop);
  CE_ADD_INTERNAL_CALL(AudioSource_IsPlaying);
  CE_ADD_INTERNAL_CALL(AudioSource_PlayOneShot);
  CE_ADD_INTERNAL_CALL(AudioSource_GetVolume);
  CE_ADD_INTERNAL_CALL(AudioSource_SetVolume);
  CE_ADD_INTERNAL_CALL(AudioSource_GetPitch);
  CE_ADD_INTERNAL_CALL(AudioSource_SetPitch);
  CE_ADD_INTERNAL_CALL(AudioSource_GetLoop);
  CE_ADD_INTERNAL_CALL(AudioSource_SetLoop);
  CE_ADD_INTERNAL_CALL(Audio_SetBusVolume);
  CE_ADD_INTERNAL_CALL(Audio_GetBusVolume);
  CE_ADD_INTERNAL_CALL(Audio_SetBusMute);
  CE_ADD_INTERNAL_CALL(AudioSource_GetClip);
  CE_ADD_INTERNAL_CALL(AudioSource_SetClip);
  CE_ADD_INTERNAL_CALL(AudioSource_GetTime);
  CE_ADD_INTERNAL_CALL(Audio_PlayClip);
  CE_ADD_INTERNAL_CALL(AudioClip_GetDuration);
  CE_ADD_INTERNAL_CALL(AudioListener_GetActive);
  CE_ADD_INTERNAL_CALL(AudioListener_SetActive);
  CE_ADD_INTERNAL_CALL(AnimationClip_GetDuration);
  CE_ADD_INTERNAL_CALL(AnimationClip_IsLooping);
  CE_ADD_INTERNAL_CALL(Avatar_SetTracking);
  CE_ADD_INTERNAL_CALL(Avatar_SetTrackingFromObjects);
  CE_ADD_INTERNAL_CALL(XR_GetFlags);
  CE_ADD_INTERNAL_CALL(XR_GetName);
  CE_ADD_INTERNAL_CALL(XR_GetRig);
  CE_ADD_INTERNAL_CALL(XR_GetPose);
  CE_ADD_INTERNAL_CALL(XR_ToWorld);
  CE_ADD_INTERNAL_CALL(XR_GetRigTransform);
  CE_ADD_INTERNAL_CALL(XR_GetHandVelocity);
  CE_ADD_INTERNAL_CALL(XR_GetHandInt);
  CE_ADD_INTERNAL_CALL(XR_GetHandFloat);
  CE_ADD_INTERNAL_CALL(XR_GetThumbstick);
  CE_ADD_INTERNAL_CALL(XR_GetButton);
  CE_ADD_INTERNAL_CALL(XR_GetControllerProfile);
  CE_ADD_INTERNAL_CALL(XR_GetHeld);
  CE_ADD_INTERNAL_CALL(XR_Grab);
  CE_ADD_INTERNAL_CALL(XR_Vibrate);
  CE_ADD_INTERNAL_CALL(XR_SetTouchOnly);
  CE_ADD_INTERNAL_CALL(XR_IsTouchOnly);
  CE_ADD_INTERNAL_CALL(XR_SetPassthrough);
  CE_ADD_INTERNAL_CALL(XRAnchors_Save);
  CE_ADD_INTERNAL_CALL(XRAnchors_Get);
  CE_ADD_INTERNAL_CALL(XRAnchors_Query);
  CE_ADD_INTERNAL_CALL(XRAnchors_Erase);
  CE_ADD_INTERNAL_CALL(XRSimulator_SetPose);
  CE_ADD_INTERNAL_CALL(XRSimulator_SetValue);
  CE_ADD_INTERNAL_CALL(XRSimulator_SetButton);
  CE_ADD_INTERNAL_CALL(XRSimulator_SetHandTracking);
  CE_ADD_INTERNAL_CALL(XRSimulator_Release);
  CE_ADD_INTERNAL_CALL(XRGrabbable_GetHeldBy);
  CE_ADD_INTERNAL_CALL(XRGrabbable_GetPinned);
  CE_ADD_INTERNAL_CALL(XRGrabbable_SetPinned);
  CE_ADD_INTERNAL_CALL(XRGrabbable_GetSecondHand);
  CE_ADD_INTERNAL_CALL(XRGrabbable_GetAnchor);
  CE_ADD_INTERNAL_CALL(XRGrabbable_GetGripStrength);
  CE_ADD_INTERNAL_CALL(XRGrabAnchor_GetStrength);
  CE_ADD_INTERNAL_CALL(XRGrabAnchor_SetStrength);
  CE_ADD_INTERNAL_CALL(XRGrabAnchor_GetLength);
  CE_ADD_INTERNAL_CALL(XRGrabAnchor_SetLength);
  CE_ADD_INTERNAL_CALL(XRGrabAnchor_GetRadius);
  CE_ADD_INTERNAL_CALL(XRGrabAnchor_SetRadius);
  CE_ADD_INTERNAL_CALL(XRGrabAnchor_GetHand);
  CE_ADD_INTERNAL_CALL(XRGrabAnchor_SetHand);
  CE_ADD_INTERNAL_CALL(XRLocomotion_GetMoveSpeed);
  CE_ADD_INTERNAL_CALL(XRLocomotion_SetMoveSpeed);
  CE_ADD_INTERNAL_CALL(XRLocomotion_GetTurnMode);
  CE_ADD_INTERNAL_CALL(XRLocomotion_SetTurnMode);
  CE_ADD_INTERNAL_CALL(XRLocomotion_GetSnapAngle);
  CE_ADD_INTERNAL_CALL(XRLocomotion_SetSnapAngle);
  CE_ADD_INTERNAL_CALL(XRLocomotion_GetTurnSpeed);
  CE_ADD_INTERNAL_CALL(XRLocomotion_SetTurnSpeed);
  CE_ADD_INTERNAL_CALL(XRAvatar_IsDriving);
  CE_ADD_INTERNAL_CALL(Database_Open);
  CE_ADD_INTERNAL_CALL(Database_Close);
  CE_ADD_INTERNAL_CALL(Database_Prepare);
  CE_ADD_INTERNAL_CALL(Database_Bind);
  CE_ADD_INTERNAL_CALL(Database_Step);
  CE_ADD_INTERNAL_CALL(Database_Reset);
  CE_ADD_INTERNAL_CALL(Database_Finalize);
  CE_ADD_INTERNAL_CALL(Database_ColumnCount);
  CE_ADD_INTERNAL_CALL(Database_ColumnName);
  CE_ADD_INTERNAL_CALL(Database_ColumnType);
  CE_ADD_INTERNAL_CALL(Database_ColumnInteger);
  CE_ADD_INTERNAL_CALL(Database_ColumnReal);
  CE_ADD_INTERNAL_CALL(Database_ColumnBytes);
  CE_ADD_INTERNAL_CALL(Database_GetInfo);
  CE_ADD_INTERNAL_CALL(Database_LastError);
  CE_ADD_INTERNAL_CALL(Crypto_HashPassword);
  CE_ADD_INTERNAL_CALL(Crypto_VerifyPassword);
  CE_ADD_INTERNAL_CALL(Crypto_RandomBytes);
  CE_ADD_INTERNAL_CALL(Application_GetDataPath);
  CE_ADD_INTERNAL_CALL(Avatar_SetGrip);
  CE_ADD_INTERNAL_CALL(Avatar_GetTracking);
  CE_ADD_INTERNAL_CALL(Avatar_IsTracked);
  CE_ADD_INTERNAL_CALL(Animator_SetFloat);
  CE_ADD_INTERNAL_CALL(Animator_SetTrigger);
  CE_ADD_INTERNAL_CALL(Animator_GetFloat);
  CE_ADD_INTERNAL_CALL(Animator_Play);
  CE_ADD_INTERNAL_CALL(Animator_IsInState);
  CE_ADD_INTERNAL_CALL(Animator_GetStateName);
  CE_ADD_INTERNAL_CALL(Animator_GetStateTime);
  CE_ADD_INTERNAL_CALL(Animator_IsInTransition);
  CE_ADD_INTERNAL_CALL(Animator_GetSpeed);
  CE_ADD_INTERNAL_CALL(Animator_SetSpeed);
  CE_ADD_INTERNAL_CALL(Animator_GetController);
  CE_ADD_INTERNAL_CALL(Animator_SetController);
  CE_ADD_INTERNAL_CALL(Graphics_GetAPI);
  CE_ADD_INTERNAL_CALL(Graphics_GetVulkanHandles);
  CE_ADD_INTERNAL_CALL(Graphics_Finish);
  CE_ADD_INTERNAL_CALL(Graphics_LockQueue);
  CE_ADD_INTERNAL_CALL(Graphics_UnlockQueue);
  CE_ADD_INTERNAL_CALL(RenderTexture_Create);
  CE_ADD_INTERNAL_CALL(RenderTexture_Release);
  CE_ADD_INTERNAL_CALL(RenderTexture_RenderScene);
  CE_ADD_INTERNAL_CALL(RenderTexture_CopyToVulkanImage);
  CE_ADD_INTERNAL_CALL(RenderTexture_GetTexture);
  CE_ADD_INTERNAL_CALL(RenderTexture_SetRenderLayers);
  CE_ADD_INTERNAL_CALL(DynamicTexture_Create);
  CE_ADD_INTERNAL_CALL(DynamicTexture_SetPixels);
  CE_ADD_INTERNAL_CALL(DynamicTexture_Resize);
  CE_ADD_INTERNAL_CALL(DynamicTexture_Release);
  CE_ADD_INTERNAL_CALL(Draw_Line);
  CE_ADD_INTERNAL_CALL(UIPointer_SetRay);
  CE_ADD_INTERNAL_CALL(UIPointer_GetPosition);
  CE_ADD_INTERNAL_CALL(UIPointer_Raycast);
  CE_ADD_INTERNAL_CALL(Input_GetTypedText);
  CE_ADD_INTERNAL_CALL(Input_WasKeyTyped);
  CE_ADD_INTERNAL_CALL(Input_CaptureKeyboard);
  CE_ADD_INTERNAL_CALL(Input_GetMouseWheel);
  CE_ADD_INTERNAL_CALL(Input_SetCursorShape);
  CE_ADD_INTERNAL_CALL(UIPointer_GetHit);
  CE_ADD_INTERNAL_CALL(Application_Quit);
  CE_ADD_INTERNAL_CALL(Application_IsEditor);
  CE_ADD_INTERNAL_CALL(Application_IsPlaying);
  CE_ADD_INTERNAL_CALL(Application_IsHeadless);
  CE_ADD_INTERNAL_CALL(Application_GetScreenSize);
  CE_ADD_INTERNAL_CALL(Application_SetFullscreen);
  CE_ADD_INTERNAL_CALL(Application_IsFullscreen);
  CE_ADD_INTERNAL_CALL(Application_SetTitle);
  CE_ADD_INTERNAL_CALL(Application_GetTime);
  CE_ADD_INTERNAL_CALL(Application_GetFrameCount);
  CE_ADD_INTERNAL_CALL(Application_GetProductName);
  CE_ADD_INTERNAL_CALL(Application_GetPackageSetting);
  CE_ADD_INTERNAL_CALL(Application_GetAndroidContext);
  CE_ADD_INTERNAL_CALL(Application_GetAssetsPath);
  CE_ADD_INTERNAL_CALL(Application_OpenURL);
  CE_ADD_INTERNAL_CALL(Application_SetTargetFrameRate);
  CE_ADD_INTERNAL_CALL(Network_StartServer);
  CE_ADD_INTERNAL_CALL(Network_Connect);
  CE_ADD_INTERNAL_CALL(Network_Stop);
  CE_ADD_INTERNAL_CALL(Network_GetMode);
  CE_ADD_INTERNAL_CALL(Network_IsConnected);
  CE_ADD_INTERNAL_CALL(Network_GetLocalClientID);
  CE_ADD_INTERNAL_CALL(Network_GetClients);
  CE_ADD_INTERNAL_CALL(Network_Disconnect);
  CE_ADD_INTERNAL_CALL(Network_SetTickRate);
  CE_ADD_INTERNAL_CALL(Network_GetTickRate);
  CE_ADD_INTERNAL_CALL(Network_PollEvent);
  CE_ADD_INTERNAL_CALL(Network_Send);
  CE_ADD_INTERNAL_CALL(Network_SendToAll);
  CE_ADD_INTERNAL_CALL(Network_Receive);
  CE_ADD_INTERNAL_CALL(Network_Spawn);
  CE_ADD_INTERNAL_CALL(Network_SetOwner);
  CE_ADD_INTERNAL_CALL(Network_GetOwner);
  CE_ADD_INTERNAL_CALL(Network_HasAuthority);
  CE_ADD_INTERNAL_CALL(Network_GetNetworkID);
  CE_ADD_INTERNAL_CALL(Network_FindByNetworkID);
  CE_ADD_INTERNAL_CALL(Network_GetStats);
  CE_ADD_INTERNAL_CALL(Network_GetClientStats);
  CE_ADD_INTERNAL_CALL(Network_SetStatsOverlay);
  CE_ADD_INTERNAL_CALL(Network_IsStatsOverlayVisible);
  CE_ADD_INTERNAL_CALL(Network_IsControlling);
  CE_ADD_INTERNAL_CALL(Network_RequestOwnership);
  CE_ADD_INTERNAL_CALL(Network_SendInput);
  CE_ADD_INTERNAL_CALL(Network_ReceiveInput);
  CE_ADD_INTERNAL_CALL(Network_PollCorrection);
  CE_ADD_INTERNAL_CALL(Network_GetCorrectionInput);
  CE_ADD_INTERNAL_CALL(Application_GetTargetFrameRate);
  CE_ADD_INTERNAL_CALL(SceneManager_LoadSceneByName);
  CE_ADD_INTERNAL_CALL(SceneManager_LoadSceneByIndex);
  CE_ADD_INTERNAL_CALL(SceneManager_ReloadScene);
  CE_ADD_INTERNAL_CALL(SceneManager_IsLoading);
  CE_ADD_INTERNAL_CALL(SceneManager_GetActiveSceneName);
  CE_ADD_INTERNAL_CALL(SceneManager_GetActiveSceneIndex);
  CE_ADD_INTERNAL_CALL(SceneManager_GetSceneCount);
  CE_ADD_INTERNAL_CALL(SceneManager_GetSceneName);
  CE_ADD_INTERNAL_CALL(Object_GetParent);
  CE_ADD_INTERNAL_CALL(Object_GetChildCount);
  CE_ADD_INTERNAL_CALL(Object_GetChild);
  CE_ADD_INTERNAL_CALL(Object_SetParent);
  CE_ADD_INTERNAL_CALL(Object_FindObjectsByName);
  CE_ADD_INTERNAL_CALL(Object_FindObjectsWithTag);
  CE_ADD_INTERNAL_CALL(Object_GetLayer);
  CE_ADD_INTERNAL_CALL(Object_SetLayer);
  CE_ADD_INTERNAL_CALL(Object_GetRenderLayers);
  CE_ADD_INTERNAL_CALL(Object_SetRenderLayers);
  CE_ADD_INTERNAL_CALL(Object_GetTag);
  CE_ADD_INTERNAL_CALL(Object_SetTag);

#pragma endregion

#pragma region Camera
  CE_ADD_INTERNAL_CALL(Camera_GetSize);
  CE_ADD_INTERNAL_CALL(Camera_SetSize);
  CE_ADD_INTERNAL_CALL(Camera_GetFOV);
  CE_ADD_INTERNAL_CALL(Camera_SetFOV);
  CE_ADD_INTERNAL_CALL(Camera_GetNear);
  CE_ADD_INTERNAL_CALL(Camera_SetNear);
  CE_ADD_INTERNAL_CALL(Camera_GetAspect);
  CE_ADD_INTERNAL_CALL(Camera_SetAspect);
  CE_ADD_INTERNAL_CALL(Camera_GetFar);
  CE_ADD_INTERNAL_CALL(Camera_SetFar);
  CE_ADD_INTERNAL_CALL(Camera_SetOrthographic);
  CE_ADD_INTERNAL_CALL(Camera_SetPerspective);
  CE_ADD_INTERNAL_CALL(Camera_GetBackgroundColor);
  CE_ADD_INTERNAL_CALL(Camera_SetBackgroundColor);
  CE_ADD_INTERNAL_CALL(Camera_GetCullingMask);
  CE_ADD_INTERNAL_CALL(Camera_SetCullingMask);
#pragma endregion

#pragma region Rigidbody2D
  CE_ADD_INTERNAL_CALL(Rigidbody2D_ApplyForce);
  CE_ADD_INTERNAL_CALL(Rigidbody2D_ApplyForceToCenter);
  CE_ADD_INTERNAL_CALL(Rigidbody2D_ApplyLinearImpulse);
  CE_ADD_INTERNAL_CALL(Rigidbody2D_ApplyLinearImpulseToCenter);

  CE_ADD_INTERNAL_CALL(Physics_RegisterEngine);
  CE_ADD_INTERNAL_CALL(Physics_UnregisterEngine);
  CE_ADD_INTERNAL_CALL(Physics_SetEngine);
  CE_ADD_INTERNAL_CALL(Physics_GetEngine);
  CE_ADD_INTERNAL_CALL(Physics_SetGravity);
  CE_ADD_INTERNAL_CALL(Physics_GetGravity);
  CE_ADD_INTERNAL_CALL(Physics_RayCast);
  CE_ADD_INTERNAL_CALL(Physics_LayerIndex);
  CE_ADD_INTERNAL_CALL(Physics_Overlap);
  CE_ADD_INTERNAL_CALL(Physics_SphereCast);
  CE_ADD_INTERNAL_CALL(Rigidbody3D_ApplyForce);
  CE_ADD_INTERNAL_CALL(Rigidbody3D_ApplyImpulse);
  CE_ADD_INTERNAL_CALL(Rigidbody3D_ApplyTorque);
  CE_ADD_INTERNAL_CALL(Rigidbody3D_SetVelocity);
  CE_ADD_INTERNAL_CALL(Rigidbody3D_GetVelocity);

  CE_ADD_INTERNAL_CALL(BoxCollider3D_GetSize);
  CE_ADD_INTERNAL_CALL(BoxCollider3D_SetSize);
  CE_ADD_INTERNAL_CALL(BoxCollider3D_GetRotation);
  CE_ADD_INTERNAL_CALL(BoxCollider3D_SetRotation);
  CE_ADD_INTERNAL_CALL(BoxCollider3D_GetOffset);
  CE_ADD_INTERNAL_CALL(BoxCollider3D_SetOffset);
  CE_ADD_INTERNAL_CALL(BoxCollider3D_GetIsTrigger);
  CE_ADD_INTERNAL_CALL(BoxCollider3D_SetIsTrigger);
  CE_ADD_INTERNAL_CALL(BoxCollider3D_GetDensity);
  CE_ADD_INTERNAL_CALL(BoxCollider3D_SetDensity);
  CE_ADD_INTERNAL_CALL(BoxCollider3D_GetFriction);
  CE_ADD_INTERNAL_CALL(BoxCollider3D_SetFriction);
  CE_ADD_INTERNAL_CALL(BoxCollider3D_GetRestitution);
  CE_ADD_INTERNAL_CALL(BoxCollider3D_SetRestitution);
  CE_ADD_INTERNAL_CALL(SphereCollider3D_GetRadius);
  CE_ADD_INTERNAL_CALL(SphereCollider3D_SetRadius);
  CE_ADD_INTERNAL_CALL(SphereCollider3D_GetOffset);
  CE_ADD_INTERNAL_CALL(SphereCollider3D_SetOffset);
  CE_ADD_INTERNAL_CALL(SphereCollider3D_GetIsTrigger);
  CE_ADD_INTERNAL_CALL(SphereCollider3D_SetIsTrigger);
  CE_ADD_INTERNAL_CALL(SphereCollider3D_GetDensity);
  CE_ADD_INTERNAL_CALL(SphereCollider3D_SetDensity);
  CE_ADD_INTERNAL_CALL(SphereCollider3D_GetFriction);
  CE_ADD_INTERNAL_CALL(SphereCollider3D_SetFriction);
  CE_ADD_INTERNAL_CALL(SphereCollider3D_GetRestitution);
  CE_ADD_INTERNAL_CALL(SphereCollider3D_SetRestitution);
  CE_ADD_INTERNAL_CALL(CapsuleCollider3D_GetRadius);
  CE_ADD_INTERNAL_CALL(CapsuleCollider3D_SetRadius);
  CE_ADD_INTERNAL_CALL(CapsuleCollider3D_GetHalfHeight);
  CE_ADD_INTERNAL_CALL(CapsuleCollider3D_SetHalfHeight);
  CE_ADD_INTERNAL_CALL(CapsuleCollider3D_GetOffset);
  CE_ADD_INTERNAL_CALL(CapsuleCollider3D_SetOffset);
  CE_ADD_INTERNAL_CALL(CapsuleCollider3D_GetIsTrigger);
  CE_ADD_INTERNAL_CALL(CapsuleCollider3D_SetIsTrigger);
  CE_ADD_INTERNAL_CALL(CapsuleCollider3D_GetDensity);
  CE_ADD_INTERNAL_CALL(CapsuleCollider3D_SetDensity);
  CE_ADD_INTERNAL_CALL(CapsuleCollider3D_GetFriction);
  CE_ADD_INTERNAL_CALL(CapsuleCollider3D_SetFriction);
  CE_ADD_INTERNAL_CALL(CapsuleCollider3D_GetRestitution);
  CE_ADD_INTERNAL_CALL(CapsuleCollider3D_SetRestitution);
  CE_ADD_INTERNAL_CALL(MeshCollider3D_GetConvex);
  CE_ADD_INTERNAL_CALL(MeshCollider3D_SetConvex);
  CE_ADD_INTERNAL_CALL(MeshCollider3D_GetOffset);
  CE_ADD_INTERNAL_CALL(MeshCollider3D_SetOffset);
  CE_ADD_INTERNAL_CALL(MeshCollider3D_GetIsTrigger);
  CE_ADD_INTERNAL_CALL(MeshCollider3D_SetIsTrigger);
  CE_ADD_INTERNAL_CALL(MeshCollider3D_GetDensity);
  CE_ADD_INTERNAL_CALL(MeshCollider3D_SetDensity);
  CE_ADD_INTERNAL_CALL(MeshCollider3D_GetFriction);
  CE_ADD_INTERNAL_CALL(MeshCollider3D_SetFriction);
  CE_ADD_INTERNAL_CALL(MeshCollider3D_GetRestitution);
  CE_ADD_INTERNAL_CALL(MeshCollider3D_SetRestitution);
#pragma endregion

#pragma region BoxCollider2D
  CE_ADD_INTERNAL_CALL(BoxCollider2D_GetOffset);
  CE_ADD_INTERNAL_CALL(BoxCollider2D_SetOffset);
  CE_ADD_INTERNAL_CALL(BoxCollider2D_GetSize);
  CE_ADD_INTERNAL_CALL(BoxCollider2D_SetSize);
  CE_ADD_INTERNAL_CALL(BoxCollider2D_GetRotation);
  CE_ADD_INTERNAL_CALL(BoxCollider2D_SetRotation);
  CE_ADD_INTERNAL_CALL(BoxCollider2D_GetDensity);
  CE_ADD_INTERNAL_CALL(BoxCollider2D_SetDensity);
  CE_ADD_INTERNAL_CALL(BoxCollider2D_GetFriction);
  CE_ADD_INTERNAL_CALL(BoxCollider2D_SetFriction);
  CE_ADD_INTERNAL_CALL(BoxCollider2D_GetRestitution);
  CE_ADD_INTERNAL_CALL(BoxCollider2D_SetRestitution);
  CE_ADD_INTERNAL_CALL(BoxCollider2D_GetRestitutionThreshold);
  CE_ADD_INTERNAL_CALL(BoxCollider2D_SetRestitutionThreshold);
#pragma endregion

#pragma region CircleCollider2D
  CE_ADD_INTERNAL_CALL(CircleCollider2D_GetOffset);
  CE_ADD_INTERNAL_CALL(CircleCollider2D_SetOffset);
  CE_ADD_INTERNAL_CALL(CircleCollider2D_GetRadius);
  CE_ADD_INTERNAL_CALL(CircleCollider2D_SetRadius);
  CE_ADD_INTERNAL_CALL(CircleCollider2D_GetDensity);
  CE_ADD_INTERNAL_CALL(CircleCollider2D_SetDensity);
  CE_ADD_INTERNAL_CALL(CircleCollider2D_GetFriction);
  CE_ADD_INTERNAL_CALL(CircleCollider2D_SetFriction);
  CE_ADD_INTERNAL_CALL(CircleCollider2D_GetRestitution);
  CE_ADD_INTERNAL_CALL(CircleCollider2D_SetRestitution);
  CE_ADD_INTERNAL_CALL(CircleCollider2D_GetRestitutionThreshold);
  CE_ADD_INTERNAL_CALL(CircleCollider2D_SetRestitutionThreshold);
#pragma endregion

#pragma region Transform
  CE_ADD_INTERNAL_CALL(Transform_GetPosition);
  CE_ADD_INTERNAL_CALL(Transform_SetPosition);
  CE_ADD_INTERNAL_CALL(Transform_GetRotation);
  CE_ADD_INTERNAL_CALL(Transform_SetRotation);
  CE_ADD_INTERNAL_CALL(Transform_GetScale);
  CE_ADD_INTERNAL_CALL(Transform_SetScale);

  CE_ADD_INTERNAL_CALL(Transform_GetLocalPosition);
  CE_ADD_INTERNAL_CALL(Transform_SetLocalPosition);
  CE_ADD_INTERNAL_CALL(Transform_GetLocalRotation);
  CE_ADD_INTERNAL_CALL(Transform_SetLocalRotation);
  CE_ADD_INTERNAL_CALL(Transform_GetLocalScale);
  CE_ADD_INTERNAL_CALL(Transform_SetLocalScale);
#pragma endregion

#pragma region Sprite

  CE_ADD_INTERNAL_CALL(MeshRenderer_GetActive);
  CE_ADD_INTERNAL_CALL(MeshRenderer_SetActive);
  CE_ADD_INTERNAL_CALL(MeshRenderer_GetMesh);
  CE_ADD_INTERNAL_CALL(MeshRenderer_SetMesh);
  CE_ADD_INTERNAL_CALL(MeshRenderer_GetMaterial);
  CE_ADD_INTERNAL_CALL(MeshRenderer_SetMaterial);
  CE_ADD_INTERNAL_CALL(MeshRenderer_GetMaterialCount);
  CE_ADD_INTERNAL_CALL(MeshRenderer_GetLod);
  CE_ADD_INTERNAL_CALL(MeshRenderer_SetLod);
  CE_ADD_INTERNAL_CALL(MeshRenderer_GetCastShadows);
  CE_ADD_INTERNAL_CALL(MeshRenderer_SetCastShadows);
  CE_ADD_INTERNAL_CALL(MeshRenderer_GetCulled);
  CE_ADD_INTERNAL_CALL(MeshRenderer_SetCulled);
  CE_ADD_INTERNAL_CALL(MeshRenderer_GetLodCount);
  CE_ADD_INTERNAL_CALL(MeshRenderer_GetBounds);
  CE_ADD_INTERNAL_CALL(Avatar_SetSize);
  CE_ADD_INTERNAL_CALL(Avatar_GetSize);
  CE_ADD_INTERNAL_CALL(XRAvatar_Measure);
  CE_ADD_INTERNAL_CALL(SpriteRenderer_GetColor);
  CE_ADD_INTERNAL_CALL(SpriteRenderer_SetColor);
  CE_ADD_INTERNAL_CALL(SpriteRenderer_GetTextureID);
  CE_ADD_INTERNAL_CALL(SpriteRenderer_SetTextureID);

#pragma endregion

#pragma region CircleRenderer
  CE_ADD_INTERNAL_CALL(CircleRenderer_GetColor);
  CE_ADD_INTERNAL_CALL(CircleRenderer_SetColor);
  CE_ADD_INTERNAL_CALL(CircleRenderer_GetThickness);
  CE_ADD_INTERNAL_CALL(CircleRenderer_SetThickness);
  CE_ADD_INTERNAL_CALL(CircleRenderer_GetFade);
  CE_ADD_INTERNAL_CALL(CircleRenderer_SetFade);
#pragma endregion

#pragma region Editor Commands
  CE_ADD_INTERNAL_CALL(Editor_ConsoleLog);
#pragma endregion

#pragma region Editor Commands
  CE_ADD_INTERNAL_CALL(Scene_InstantiatePrefab);
  CE_ADD_INTERNAL_CALL(Scene_DestroyObject);
  CE_ADD_INTERNAL_CALL(Scene_FindObjectsWithScript);
#pragma endregion

  RegisterUIFunctions(); // UI components, Object active state / name
  EditorScripting::RegisterInternalCalls(); // CatEngine::Editor / Gizmos / Handles


}
} // namespace CatEngine
