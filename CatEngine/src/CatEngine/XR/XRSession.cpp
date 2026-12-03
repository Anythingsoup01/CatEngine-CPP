#include "cepch.h" // IWYU pragma: keep

#include "CatEngine/XR/XRInternal.h"

#include "CatEngine/Platform/Vulkan/VulkanContext.h"
#include "CatEngine/Project/Project.h"
#include "CatEngine/Renderer/ExternalRendering.h"
#include "CatEngine/Renderer/RenderAPI.h"
#include "CatEngine/Scene/Components/XR/XRComponents.h"
#include "CatEngine/Scene/Scene.h"
#include "CatEngine/XR/XRBindings.h"

#define XR_USE_GRAPHICS_API_VULKAN
#if defined(__ANDROID__)
// Android (Meta Quest): the loader is given the app's Java VM and activity first (CreateInstance).
#define XR_USE_PLATFORM_ANDROID
#include "CatEngine/Platform/Android/AndroidApp.h"
#include <android_native_app_glue.h>
#include <jni.h>
#elif defined(__linux__)
#include <fcntl.h>
#include <unistd.h>
#endif
#include <vulkan/vulkan.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#include <chrono>
#include <future>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

// ---------------------------------------------------------------------------------------------
// The OpenXR session. Each frame (XR.cpp runs it, before the scene's scripts):
//   (frame N's update)    give last frame's images back and end it (the runtime shows it), wait for
//                         the runtime's frame, begin it, read the poses and input; once everything
//                         has moved, for each eye: take a swapchain image, render the scene from
//                         the eye into a texture and have it copied into the image
//   (engine, frame N)     renders and copies, then submits it all
// Without a headset it keeps looking for one.
// Passthrough goes under the eyes' layer (Meta's passthrough layer), or the runtime blends by the
// eyes' alpha, or the background is a key colour for a streamer. Saved places are headset spatial
// anchors where there are any, and rig-space poses in a file either way (XR.cpp).
// ---------------------------------------------------------------------------------------------

namespace CatEngine::XRDetail::Session {

namespace {
std::string ProductName() {
  if (!Project::GetActive())
    return {};
  const ProjectConfig &c = Project::GetConfig();
  return c.Player.Title.empty() ? c.Name : c.Player.Title;
}
bool IsQuest() { return Get().Device == XRDevice::Quest2 || Get().Device == XRDevice::Quest3; }
// The engine's queue, held while the runtime may submit on it (VulkanContext::LockQueue: the
// engine's present thread submits too).
std::unique_lock<std::recursive_mutex> QueueLock() {
  return VulkanContext::IsAlive() ? VulkanContext::Get().LockQueue() : std::unique_lock<std::recursive_mutex>();
}
} // namespace

using namespace XRDetail;

namespace {

// SteamVR's client runs inside the game and writes its own log ("[Info] - ...") straight to the
// terminal the whole time it runs, as does the vrserver it starts (which inherits the terminal):
// a lot of writing, every frame at times. From starting the runtime until it's gone, standard
// output and error point at /dev/null instead, unless Settings > XR > Runtime Log is on. The
// engine's own log keeps its copy of the terminal (Log::Init), and the Console keeps everything.
struct QuietRuntime {
  int Out = -1, Err = -1;
  QuietRuntime() {
#if defined(__linux__) && !defined(__ANDROID__) // (Android's output is the engine's log: logcat)
    if (Project::GetActive() && Project::GetConfig().XR.RuntimeLog)
      return;
    std::fflush(stdout);
    std::fflush(stderr);
    const int null = open("/dev/null", O_WRONLY | O_CLOEXEC);
    if (null < 0)
      return;
    Out = fcntl(1, F_DUPFD_CLOEXEC, 3); // (not passed on to the processes the runtime starts)
    Err = fcntl(2, F_DUPFD_CLOEXEC, 3);
    dup2(null, 1);
    dup2(null, 2);
    close(null);
#endif
  }
  ~QuietRuntime() {
#if defined(__linux__) && !defined(__ANDROID__)
    std::fflush(stdout);
    std::fflush(stderr);
    if (Out >= 0)
      dup2(Out, 1), close(Out);
    if (Err >= 0)
      dup2(Err, 2), close(Err);
#endif
  }
  QuietRuntime(const QuietRuntime &) = delete;
  QuietRuntime &operator=(const QuietRuntime &) = delete;
};
QuietRuntime *s_Quiet = nullptr; // (while the runtime is loaded: CreateInstance to DestroyAll)

constexpr int kButtons = (int)XRButton::Count, kTouches = (int)XRTouch::Count;

struct Eye {
  XrSwapchain Swapchain = XR_NULL_HANDLE;
  int32_t Width = 0, Height = 0;
  std::vector<XrSwapchainImageVulkanKHR> Images;
  uint32_t Target = 0;
  bool Acquired = false;
};

struct HandIO {
  XrPath Path = XR_NULL_PATH;
  XrSpace Grip = XR_NULL_HANDLE, Aim = XR_NULL_HANDLE;
  XrHandTrackerEXT Tracker = XR_NULL_HANDLE;
};

// The instance outlives sessions: it stays while the rig waits for a headset.
struct SessionData {
  XrInstance Instance = XR_NULL_HANDLE;
  bool HandTrackingExtension = false;
  bool PassthroughExtension = false; // XR_FB_passthrough
  bool AnchorExtensions = false;     // XR_FB_spatial_entity, _storage, _query
  XrSystemId System = XR_NULL_SYSTEM_ID;
  XrSession Handle = XR_NULL_HANDLE;
  XrSpace AppSpace = XR_NULL_HANDLE, ViewSpace = XR_NULL_HANDLE;
  XrSessionState State = XR_SESSION_STATE_UNKNOWN;
  XrEnvironmentBlendMode BlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
  bool AlphaBlend = false; // the runtime can blend the eyes over its cameras
  bool Running = false, Lost = false, InstanceLost = false;

  // Passthrough (Meta's layer)
  XrPassthroughFB Passthrough = XR_NULL_HANDLE;
  XrPassthroughLayerFB PassthroughLayer = XR_NULL_HANDLE;
  bool PassthroughStarted = false;
  XRPassthroughMode FrameMode = XRPassthroughMode::None; // (how the pending frame was rendered)
  PFN_xrCreatePassthroughFB CreatePassthrough = nullptr;
  PFN_xrDestroyPassthroughFB DestroyPassthrough = nullptr;
  PFN_xrPassthroughStartFB StartPassthrough = nullptr;
  PFN_xrPassthroughPauseFB PausePassthrough = nullptr;
  PFN_xrCreatePassthroughLayerFB CreatePassthroughLayer = nullptr;
  PFN_xrDestroyPassthroughLayerFB DestroyPassthroughLayer = nullptr;
  PFN_xrPassthroughLayerResumeFB ResumePassthroughLayer = nullptr;
  PFN_xrPassthroughLayerPauseFB PausePassthroughLayer = nullptr;

  // Spatial anchors
  bool Anchors = false;         // the headset has them (this session)
  bool AnchorsQueried = false;  // the saved ones have been asked for
  std::vector<std::pair<XrAsyncRequestIdFB, std::string>> AnchorCreates; // (request, name)
  PFN_xrCreateSpatialAnchorFB CreateAnchor = nullptr;
  PFN_xrSetSpaceComponentStatusFB SetComponentStatus = nullptr;
  PFN_xrSaveSpaceFB SaveSpace = nullptr;
  PFN_xrEraseSpaceFB EraseSpace = nullptr;
  PFN_xrQuerySpacesFB QuerySpaces = nullptr;
  PFN_xrRetrieveSpaceQueryResultsFB RetrieveQuery = nullptr;

  Eye Eyes[2];
  XrView Views[2] = {{XR_TYPE_VIEW}, {XR_TYPE_VIEW}};
  XrCompositionLayerProjectionView LayerViews[2] = {{XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}, {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}};

  XrActionSet Actions = XR_NULL_HANDLE;
  XrAction GripPose = XR_NULL_HANDLE, AimPose = XR_NULL_HANDLE, Trigger = XR_NULL_HANDLE, Squeeze = XR_NULL_HANDLE,
           Stick = XR_NULL_HANDLE, Haptic = XR_NULL_HANDLE;
  XrAction Buttons[4] = {};  // primary, secondary, menu, thumbstick click
  XrAction Touches[kTouches] = {};
  HandIO Hands[2];
  PFN_xrLocateHandJointsEXT LocateJoints = nullptr;

  bool FramePending = false, Rendered = false;
  XrTime DisplayTime = 0;
};

SessionData *s_XR = nullptr; // (the instance outlives sessions: it stays while the rig waits for a headset)

// Looking for the runtime and a headset. Starting a runtime (SteamVR's server, say) or asking it
// for a headset can take seconds, so on a desktop it's done on a thread of its own while the game
// goes on; nothing else touches the instance meanwhile (there's no session yet). Android's loader
// needs the app's Java thread, and a Quest always has its headset: done in place there.
struct SearchResult {
  bool Instance = false, Headset = false;
};
std::future<SearchResult> s_Search;
#if defined(__ANDROID__)
constexpr bool kSearchOnAThread = false;
#else
constexpr bool kSearchOnAThread = true;
#endif
Status s_Status = Status::Idle;
enum class SessionResult { Created, NoHeadset, Refused };

bool Check(XrResult result, const char *what) {
  if (XR_SUCCEEDED(result))
    return true;
  char text[XR_MAX_RESULT_STRING_SIZE] = "";
  if (s_XR && s_XR->Instance)
    xrResultToString(s_XR->Instance, result, text);
  CE_CLI_ERROR("XR: {} failed ({} {})", what, (int)result, text);
  return false;
}

XRPose ToPose(const XrPosef &p, bool valid) {
  return MakeXRPose({p.position.x, p.position.y, p.position.z}, glm::quat(p.orientation.w, p.orientation.x, p.orientation.y, p.orientation.z),
                  valid);
}

XRPose Locate(XrSpace space, XrSpace base, XrTime time) {
  XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
  if (!space || XR_FAILED(xrLocateSpace(space, base, time, &loc)))
    return {};
  const bool valid = (loc.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT) && (loc.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT);
  return ToPose(loc.pose, valid);
}

template <typename Fn> Fn Proc(const char *name) {
  PFN_xrVoidFunction fn = nullptr;
  xrGetInstanceProcAddr(s_XR->Instance, name, &fn);
  return reinterpret_cast<Fn>(fn);
}

XrPath Path(const char *path) {
  XrPath out = XR_NULL_PATH;
  xrStringToPath(s_XR->Instance, path, &out);
  return out;
}

// ---- Input actions ----

XrAction MakeAction(XrActionType type, const char *name, const char *label) {
  XrActionCreateInfo info{XR_TYPE_ACTION_CREATE_INFO};
  info.actionType = type;
  std::strncpy(info.actionName, name, XR_MAX_ACTION_NAME_SIZE - 1);
  std::strncpy(info.localizedActionName, label, XR_MAX_LOCALIZED_ACTION_NAME_SIZE - 1);
  XrPath hands[2] = {s_XR->Hands[0].Path, s_XR->Hands[1].Path};
  info.countSubactionPaths = 2;
  info.subactionPaths = hands;
  XrAction action = XR_NULL_HANDLE;
  Check(xrCreateAction(s_XR->Actions, &info, &action), name);
  return action;
}

using Bindings = std::vector<std::pair<XrAction, std::string>>;

// Bindings for one controller type; a runtime without that type just says no.
void Suggest(const char *profile, const Bindings &bindings) {
  std::vector<XrActionSuggestedBinding> list;
  for (const auto &[action, path] : bindings)
    if (action)
      if (const XrPath p = Path(path.c_str()))
        list.push_back({action, p});
  XrInteractionProfileSuggestedBinding info{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
  info.interactionProfile = Path(profile);
  info.suggestedBindings = list.data();
  info.countSuggestedBindings = (uint32_t)list.size();
  xrSuggestInteractionProfileBindings(s_XR->Instance, &info);
}

bool CreateInput() {
  SessionData &s = *s_XR;
  s.Hands[0].Path = Path("/user/hand/left");
  s.Hands[1].Path = Path("/user/hand/right");
  XrActionSetCreateInfo setInfo{XR_TYPE_ACTION_SET_CREATE_INFO};
  std::strcpy(setInfo.actionSetName, "gameplay");
  std::strcpy(setInfo.localizedActionSetName, "Gameplay");
  if (!Check(xrCreateActionSet(s.Instance, &setInfo, &s.Actions), "creating the input actions"))
    return false;
  s.GripPose = MakeAction(XR_ACTION_TYPE_POSE_INPUT, "grip_pose", "Hand");
  s.AimPose = MakeAction(XR_ACTION_TYPE_POSE_INPUT, "aim_pose", "Pointer");
  s.Trigger = MakeAction(XR_ACTION_TYPE_FLOAT_INPUT, "trigger", "Trigger");
  s.Squeeze = MakeAction(XR_ACTION_TYPE_FLOAT_INPUT, "squeeze", "Grip");
  s.Stick = MakeAction(XR_ACTION_TYPE_VECTOR2F_INPUT, "thumbstick", "Thumbstick");
  s.Buttons[0] = MakeAction(XR_ACTION_TYPE_BOOLEAN_INPUT, "primary", "Primary Button");
  s.Buttons[1] = MakeAction(XR_ACTION_TYPE_BOOLEAN_INPUT, "secondary", "Secondary Button");
  s.Buttons[2] = MakeAction(XR_ACTION_TYPE_BOOLEAN_INPUT, "menu", "Menu");
  s.Buttons[3] = MakeAction(XR_ACTION_TYPE_BOOLEAN_INPUT, "thumbstick_click", "Thumbstick Click");
  s.Touches[(int)XRTouch::Trigger] = MakeAction(XR_ACTION_TYPE_BOOLEAN_INPUT, "trigger_touch", "Trigger Touch");
  s.Touches[(int)XRTouch::Thumbstick] = MakeAction(XR_ACTION_TYPE_BOOLEAN_INPUT, "thumbstick_touch", "Thumbstick Touch");
  s.Touches[(int)XRTouch::Primary] = MakeAction(XR_ACTION_TYPE_BOOLEAN_INPUT, "primary_touch", "Primary Touch");
  s.Touches[(int)XRTouch::Secondary] = MakeAction(XR_ACTION_TYPE_BOOLEAN_INPUT, "secondary_touch", "Secondary Touch");
  s.Haptic = MakeAction(XR_ACTION_TYPE_VIBRATION_OUTPUT, "haptic", "Vibration");

  // The project's bindings (Tools > XR Interaction Binds), one suggestion per controller type.
  const XrAction actions[] = {s.GripPose,  s.AimPose,   s.Trigger,    s.Squeeze,    s.Stick,
                              s.Buttons[0], s.Buttons[1], s.Buttons[2], s.Buttons[3], s.Touches[0],
                              s.Touches[1], s.Touches[2], s.Touches[3], s.Haptic};
  static_assert(sizeof(actions) / sizeof(actions[0]) == 14, "one per XRBindings::Actions()");
  const std::vector<XRBindings::Binding> bindings = XRBindings::Load();
  for (const XRBindings::Profile &profile : XRBindings::Profiles()) {
    Bindings b;
    for (const XRBindings::Binding &binding : bindings) {
      if (binding.Profile != profile.Path)
        continue;
      const auto &list = XRBindings::Actions();
      const auto it = std::find_if(list.begin(), list.end(), [&](const auto &a) { return binding.Action == a.Name; });
      if (it == list.end())
        continue;
      // (an unknown path, or one the hand doesn't have, would make the runtime refuse them all)
      const XRBindings::Input *input = XRBindings::FindInput(profile, binding.Input);
      if (!input || !XRBindings::Fits(it->Type, input->Type))
        continue;
      const XrAction action = actions[it - list.begin()];
      if (binding.On != XRBindings::Hands::Right && input->On != XRBindings::Hands::Right)
        b.push_back({action, "/user/hand/left/" + binding.Input});
      if (binding.On != XRBindings::Hands::Left && input->On != XRBindings::Hands::Left)
        b.push_back({action, "/user/hand/right/" + binding.Input});
    }
    if (!b.empty())
      Suggest(profile.Path, b);
  }

  XrSessionActionSetsAttachInfo attach{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
  attach.countActionSets = 1;
  attach.actionSets = &s.Actions;
  if (!Check(xrAttachSessionActionSets(s.Handle, &attach), "attaching the input actions"))
    return false;
  for (HandIO &h : s.Hands)
    for (auto [action, space] : {std::pair{s.GripPose, &h.Grip}, std::pair{s.AimPose, &h.Aim}}) {
      XrActionSpaceCreateInfo info{XR_TYPE_ACTION_SPACE_CREATE_INFO};
      info.action = action;
      info.subactionPath = h.Path;
      info.poseInActionSpace.orientation.w = 1.0f;
      xrCreateActionSpace(s.Handle, &info, space);
    }
  return true;
}

void UpdateProfiles() {
  SessionData &s = *s_XR;
  for (int h = 0; h < 2; ++h) {
    XrInteractionProfileState state{XR_TYPE_INTERACTION_PROFILE_STATE};
    std::string name;
    if (XR_SUCCEEDED(xrGetCurrentInteractionProfile(s.Handle, s.Hands[h].Path, &state)) && state.interactionProfile) {
      char text[XR_MAX_PATH_LENGTH] = "";
      uint32_t length = 0;
      xrPathToString(s.Instance, state.interactionProfile, XR_MAX_PATH_LENGTH, &length, text);
      name = text;
    }
    Get().Hands[h].Profile = name;
  }
}

// Presses with hysteresis: firmly in to press, well out to let go.
void Threshold(bool &button, float value) { button = button ? value > 0.45f : value > 0.7f; }

void ReadControllers() {
  SessionData &s = *s_XR;
  State &st = Get();
  const bool focused = s.State == XR_SESSION_STATE_FOCUSED;
  if (focused) {
    XrActiveActionSet active{s.Actions, XR_NULL_PATH};
    XrActionsSyncInfo sync{XR_TYPE_ACTIONS_SYNC_INFO};
    sync.countActiveActionSets = 1;
    sync.activeActionSets = &active;
    xrSyncActions(s.Handle, &sync);
  }
  for (int h = 0; h < 2; ++h) {
    HandState &hand = st.Hands[h];
    XrActionStateGetInfo get{XR_TYPE_ACTION_STATE_GET_INFO};
    get.subactionPath = s.Hands[h].Path;
    XrActionStatePose pose{XR_TYPE_ACTION_STATE_POSE};
    get.action = s.GripPose;
    const bool active = focused && XR_SUCCEEDED(xrGetActionStatePose(s.Handle, &get, &pose)) && pose.isActive;
    hand.Source = active ? XRInputSource::Controller : XRInputSource::None;
    hand.Grip = active ? Locate(s.Hands[h].Grip, s.AppSpace, s.DisplayTime) : XRPose{};
    hand.Aim = active ? Locate(s.Hands[h].Aim, s.AppSpace, s.DisplayTime) : XRPose{};
    auto readFloat = [&](XrAction action) {
      XrActionStateFloat state{XR_TYPE_ACTION_STATE_FLOAT};
      get.action = action;
      return active && XR_SUCCEEDED(xrGetActionStateFloat(s.Handle, &get, &state)) && state.isActive ? state.currentState : 0.0f;
    };
    auto readBool = [&](XrAction action) {
      XrActionStateBoolean state{XR_TYPE_ACTION_STATE_BOOLEAN};
      get.action = action;
      return active && action && XR_SUCCEEDED(xrGetActionStateBoolean(s.Handle, &get, &state)) && state.isActive && state.currentState;
    };
    hand.Trigger = readFloat(s.Trigger);
    hand.Squeeze = readFloat(s.Squeeze);
    XrActionStateVector2f stick{XR_TYPE_ACTION_STATE_VECTOR2F};
    get.action = s.Stick;
    hand.Stick = active && XR_SUCCEEDED(xrGetActionStateVector2f(s.Handle, &get, &stick)) && stick.isActive
                     ? glm::vec2(stick.currentState.x, stick.currentState.y)
                     : glm::vec2(0.0f);
    for (int b = 0; b < 4; ++b)
      hand.Buttons[b] = readBool(s.Buttons[b]);
    Threshold(hand.Buttons[(int)XRButton::Trigger], hand.Trigger);
    Threshold(hand.Buttons[(int)XRButton::Grip], hand.Squeeze);
    for (int t = 0; t < kTouches; ++t)
      hand.Touches[t] = readBool(s.Touches[t]);
  }
}

// ---- Hand tracking ----

void ReadHands() {
  SessionData &s = *s_XR;
  State &st = Get();
  for (int h = 0; h < 2; ++h) {
    HandState &hand = st.Hands[h];
    hand.Tracked = false;
    if (!s.Hands[h].Tracker || !s.LocateJoints)
      continue;
    XrHandJointLocationEXT joints[XR_HAND_JOINT_COUNT_EXT];
    XrHandJointLocationsEXT locations{XR_TYPE_HAND_JOINT_LOCATIONS_EXT};
    locations.jointCount = XR_HAND_JOINT_COUNT_EXT;
    locations.jointLocations = joints;
    XrHandJointsLocateInfoEXT info{XR_TYPE_HAND_JOINTS_LOCATE_INFO_EXT};
    info.baseSpace = s.AppSpace;
    info.time = s.DisplayTime;
    if (XR_FAILED(s.LocateJoints(s.Hands[h].Tracker, &info, &locations)) || !locations.isActive)
      continue;
    hand.Tracked = true;
    for (int j = 0; j < XR_HAND_JOINT_COUNT_EXT; ++j) {
      const bool valid = (joints[j].locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT) != 0;
      hand.Joints[j] = ToPose(joints[j].pose, valid);
      hand.Radii[j] = joints[j].radius;
    }
  }
}

// ---- Frames ----

// Frame N, after the engine submitted it: the images back to the runtime, and the frame shown.
void EndPendingFrame() {
  SessionData &s = *s_XR;
  if (!s.FramePending)
    return;
  auto queue = QueueLock();
  bool all = s.Rendered;
  for (Eye &eye : s.Eyes)
    if (eye.Acquired) {
      XrSwapchainImageReleaseInfo release{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
      xrReleaseSwapchainImage(eye.Swapchain, &release);
      eye.Acquired = false;
    } else {
      all = false;
    }
  // Passthrough: the cameras under the eyes (Meta's layer), or blended by the runtime; either way
  // the eyes' alpha says where the room shows through (the background clears to alpha 0).
  const XRPassthroughMode mode = s.FrameMode;
  XrCompositionLayerProjection layer{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
  layer.space = s.AppSpace;
  layer.viewCount = 2;
  layer.views = s.LayerViews;
  if (mode == XRPassthroughMode::Layer || mode == XRPassthroughMode::AlphaBlend)
    layer.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT | XR_COMPOSITION_LAYER_UNPREMULTIPLIED_ALPHA_BIT;
  XrCompositionLayerPassthroughFB passthrough{XR_TYPE_COMPOSITION_LAYER_PASSTHROUGH_FB};
  passthrough.flags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
  passthrough.layerHandle = s.PassthroughLayer;
  const XrCompositionLayerBaseHeader *layers[2];
  uint32_t count = 0;
  if (mode == XRPassthroughMode::Layer && s.PassthroughLayer)
    layers[count++] = (const XrCompositionLayerBaseHeader *)&passthrough;
  if (all)
    layers[count++] = (const XrCompositionLayerBaseHeader *)&layer;
  XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO};
  end.displayTime = s.DisplayTime;
  end.environmentBlendMode = mode == XRPassthroughMode::AlphaBlend ? XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND : s.BlendMode;
  end.layerCount = count;
  end.layers = count ? layers : nullptr;
  xrEndFrame(s.Handle, &end);
  s.FramePending = false;
  s.Rendered = false;
}

// ---- Spatial anchors ----

std::string UuidToString(const XrUuidEXT &u) {
  static const char *hex = "0123456789abcdef";
  std::string out;
  for (uint8_t b : u.data)
    out += hex[b >> 4], out += hex[b & 15];
  return out;
}

bool UuidFromString(const std::string &text, XrUuidEXT &u) {
  if (text.size() != 2 * XR_UUID_SIZE_EXT)
    return false;
  for (int i = 0; i < XR_UUID_SIZE_EXT; ++i)
    u.data[i] = (uint8_t)std::strtoul(text.substr(i * 2, 2).c_str(), nullptr, 16);
  return true;
}

Anchor *AnchorWithSpace(XrSpace space) {
  for (auto &[name, a] : Get().Anchors)
    if (a.Space == (uint64_t)space)
      return &a;
  return nullptr;
}

void SaveAnchorToHeadset(Anchor &a) {
  SessionData &s = *s_XR;
  XrSpaceSaveInfoFB info{XR_TYPE_SPACE_SAVE_INFO_FB};
  info.space = (XrSpace)a.Space;
  info.location = XR_SPACE_STORAGE_LOCATION_LOCAL_FB;
  info.persistenceMode = XR_SPACE_PERSISTENCE_MODE_INDEFINITE_FB;
  XrAsyncRequestIdFB request = 0;
  const XrResult result = s.SaveSpace(s.Handle, &info, &request);
  if (result == XR_ERROR_SPACE_COMPONENT_NOT_ENABLED_FB) { // (storable first, then saved when it is)
    XrSpaceComponentStatusSetInfoFB status{XR_TYPE_SPACE_COMPONENT_STATUS_SET_INFO_FB};
    status.componentType = XR_SPACE_COMPONENT_TYPE_STORABLE_FB;
    status.enabled = XR_TRUE;
    s.SetComponentStatus((XrSpace)a.Space, &status, &request);
  } else {
    Check(result, "saving a spatial anchor");
  }
}

void HandleAnchorEvent(const XrEventDataBuffer &event) {
  SessionData &s = *s_XR;
  State &st = Get();
  switch (event.type) {
  case XR_TYPE_EVENT_DATA_SPATIAL_ANCHOR_CREATE_COMPLETE_FB: {
    const auto &e = reinterpret_cast<const XrEventDataSpatialAnchorCreateCompleteFB &>(event);
    auto it = std::find_if(s.AnchorCreates.begin(), s.AnchorCreates.end(), [&](const auto &c) { return c.first == e.requestId; });
    if (it == s.AnchorCreates.end())
      break;
    const std::string name = it->second;
    s.AnchorCreates.erase(it);
    auto found = st.Anchors.find(name);
    if (XR_FAILED(e.result) || found == st.Anchors.end()) {
      if (XR_FAILED(e.result))
        CE_CLI_WARN("XR: the headset couldn't anchor '{}' ({}); it's kept in room space.", name, (int)e.result);
      else if (e.space)
        xrDestroySpace(e.space); // (erased while it was being made)
      break;
    }
    found->second.Space = (uint64_t)e.space;
    SaveAnchorToHeadset(found->second);
    break;
  }
  case XR_TYPE_EVENT_DATA_SPACE_SET_STATUS_COMPLETE_FB: {
    const auto &e = reinterpret_cast<const XrEventDataSpaceSetStatusCompleteFB &>(event);
    Anchor *a = AnchorWithSpace(e.space);
    if (a && XR_SUCCEEDED(e.result) && e.componentType == XR_SPACE_COMPONENT_TYPE_STORABLE_FB && a->Uuid.empty())
      SaveAnchorToHeadset(*a);
    break;
  }
  case XR_TYPE_EVENT_DATA_SPACE_SAVE_COMPLETE_FB: {
    const auto &e = reinterpret_cast<const XrEventDataSpaceSaveCompleteFB &>(event);
    if (Anchor *a = AnchorWithSpace(e.space)) {
      if (XR_SUCCEEDED(e.result)) {
        a->Uuid = UuidToString(e.uuid);
        st.AnchorsChanged = true;
      } else {
        CE_CLI_WARN("XR: the headset couldn't save an anchor ({}); it's kept in room space.", (int)e.result);
      }
    }
    break;
  }
  case XR_TYPE_EVENT_DATA_SPACE_QUERY_RESULTS_AVAILABLE_FB: {
    const auto &e = reinterpret_cast<const XrEventDataSpaceQueryResultsAvailableFB &>(event);
    XrSpaceQueryResultsFB results{XR_TYPE_SPACE_QUERY_RESULTS_FB};
    if (XR_FAILED(s.RetrieveQuery(s.Handle, e.requestId, &results)) || results.resultCountOutput == 0)
      break;
    std::vector<XrSpaceQueryResultFB> list(results.resultCountOutput);
    results.resultCapacityInput = (uint32_t)list.size();
    results.results = list.data();
    if (XR_FAILED(s.RetrieveQuery(s.Handle, e.requestId, &results)))
      break;
    for (const XrSpaceQueryResultFB &r : list) {
      const std::string uuid = UuidToString(r.uuid);
      Anchor *match = nullptr;
      for (auto &[name, a] : st.Anchors)
        if (a.Uuid == uuid && !a.Space)
          match = &a;
      if (!match) {
        xrDestroySpace(r.space);
        continue;
      }
      match->Space = (uint64_t)r.space;
      match->Querying = false;
      XrSpaceComponentStatusSetInfoFB status{XR_TYPE_SPACE_COMPONENT_STATUS_SET_INFO_FB};
      status.componentType = XR_SPACE_COMPONENT_TYPE_LOCATABLE_FB;
      status.enabled = XR_TRUE;
      XrAsyncRequestIdFB request = 0;
      s.SetComponentStatus(r.space, &status, &request); // (already on is fine: it's located below either way)
    }
    break;
  }
  case XR_TYPE_EVENT_DATA_SPACE_QUERY_COMPLETE_FB:
    for (auto &[name, a] : st.Anchors)
      if (a.Querying) {
        a.Querying = false;
        CE_CLI_INFO("XR: the headset has no anchor for '{}' any more; its room-space place stands in.", name);
      }
    break;
  default:
    break;
  }
}

// Each frame: new places anchored, saved ones looked for (once a session), anchored ones located.
void UpdateAnchors() {
  SessionData &s = *s_XR;
  State &st = Get();
  if (!s.Anchors) {
    for (auto &[name, a] : st.Anchors)
      a.WantsAnchor = false;
    st.ErasedAnchors.clear();
    return;
  }
  for (Anchor &gone : st.ErasedAnchors)
    if (gone.Space) {
      XrSpaceEraseInfoFB erase{XR_TYPE_SPACE_ERASE_INFO_FB};
      erase.space = (XrSpace)gone.Space;
      erase.location = XR_SPACE_STORAGE_LOCATION_LOCAL_FB;
      XrAsyncRequestIdFB request = 0;
      s.EraseSpace(s.Handle, &erase, &request); // (the space itself goes with the session)
    }
  st.ErasedAnchors.clear();

  std::vector<XrUuidEXT> wanted;
  for (auto &[name, a] : st.Anchors) {
    if (a.WantsAnchor) { // (a new place: the old anchor erased, a new one made where it is now)
      a.WantsAnchor = false;
      if (a.Space) {
        XrSpaceEraseInfoFB erase{XR_TYPE_SPACE_ERASE_INFO_FB};
        erase.space = (XrSpace)a.Space;
        erase.location = XR_SPACE_STORAGE_LOCATION_LOCAL_FB;
        XrAsyncRequestIdFB request = 0;
        s.EraseSpace(s.Handle, &erase, &request);
        a.Space = 0;
      }
      a.Uuid.clear();
      a.Located = a.Querying = false;
      XrSpatialAnchorCreateInfoFB info{XR_TYPE_SPATIAL_ANCHOR_CREATE_INFO_FB};
      info.space = s.AppSpace;
      info.poseInSpace.position = {a.Pose.Position.x, a.Pose.Position.y, a.Pose.Position.z};
      info.poseInSpace.orientation = {a.Pose.Rotation.x, a.Pose.Rotation.y, a.Pose.Rotation.z, a.Pose.Rotation.w};
      info.time = s.DisplayTime;
      XrAsyncRequestIdFB request = 0;
      if (Check(s.CreateAnchor(s.Handle, &info, &request), "anchoring a place"))
        s.AnchorCreates.push_back({request, name});
    } else if (!s.AnchorsQueried && !a.Uuid.empty() && !a.Space) {
      XrUuidEXT uuid;
      if (UuidFromString(a.Uuid, uuid)) {
        wanted.push_back(uuid);
        a.Querying = true;
      }
    }
    if (a.Space) { // (its pose: the headset's, as tracking corrects it)
      const XRPose pose = Locate((XrSpace)a.Space, s.AppSpace, s.DisplayTime);
      if (pose.Valid) {
        if (!a.Located)
          CE_CLI_INFO("XR: found '{}' where it was left.", name);
        a.Pose = pose;
        a.Located = true;
      }
    }
  }
  if (!s.AnchorsQueried) {
    s.AnchorsQueried = true;
    if (!wanted.empty()) {
      XrSpaceStorageLocationFilterInfoFB where{XR_TYPE_SPACE_STORAGE_LOCATION_FILTER_INFO_FB};
      where.location = XR_SPACE_STORAGE_LOCATION_LOCAL_FB;
      XrSpaceUuidFilterInfoFB filter{XR_TYPE_SPACE_UUID_FILTER_INFO_FB};
      filter.next = &where;
      filter.uuidCount = (uint32_t)wanted.size();
      filter.uuids = wanted.data();
      XrSpaceQueryInfoFB query{XR_TYPE_SPACE_QUERY_INFO_FB};
      query.queryAction = XR_SPACE_QUERY_ACTION_LOAD_FB;
      query.maxResultCount = (uint32_t)wanted.size();
      query.filter = (const XrSpaceFilterInfoBaseHeaderFB *)&filter;
      XrAsyncRequestIdFB request = 0;
      if (!Check(s.QuerySpaces(s.Handle, (const XrSpaceQueryInfoBaseHeaderFB *)&query, &request), "looking for saved anchors"))
        for (auto &[name, a] : st.Anchors)
          a.Querying = false;
    }
  }
}

void PollEvents() {
  SessionData &s = *s_XR;
  XrEventDataBuffer event{XR_TYPE_EVENT_DATA_BUFFER};
  while (xrPollEvent(s.Instance, &event) == XR_SUCCESS) {
    if (event.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED && s.Handle) {
      s.State = reinterpret_cast<const XrEventDataSessionStateChanged *>(&event)->state;
      if (s.State == XR_SESSION_STATE_READY) {
        XrSessionBeginInfo begin{XR_TYPE_SESSION_BEGIN_INFO};
        begin.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
        XrResult begun;
        {
          auto queue = QueueLock();
          begun = xrBeginSession(s.Handle, &begin);
        }
        s.Running = Check(begun, "starting the session");
        if (s.Running)
          CE_CLI_INFO("XR: running on {}", Get().SystemName);
      } else if (s.State == XR_SESSION_STATE_STOPPING) {
        {
          auto queue = QueueLock();
          xrEndSession(s.Handle);
        }
        s.Running = false;
      } else if (s.State == XR_SESSION_STATE_EXITING || s.State == XR_SESSION_STATE_LOSS_PENDING) {
        s.Running = false;
        s.Lost = true;
      }
    } else if (event.type == XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED && s.Handle) {
      UpdateProfiles();
    } else if (event.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING) {
      s.Running = false;
      s.Lost = s.InstanceLost = true;
    } else if (s.Handle && s.Anchors) {
      HandleAnchorEvent(event);
    }
    event = {XR_TYPE_EVENT_DATA_BUFFER};
  }
}

} // namespace
// ---- Setting up and tearing down ----

void DestroySession() {
  SessionData &s = *s_XR;
  // The engine may have recorded copies into the eyes' images this frame (not yet run): they run
  // now, before the images go back to the runtime, or the GPU would write into freed images.
  if (s.Handle)
    ExternalRendering::WaitForGPU();
  if (s.FramePending && s.Handle) {
    EndPendingFrame();
    // (xrEndFrame submitted the runtime's own GPU work: it finishes before the runtime frees what
    // it uses, with the swapchains and session below)
    ExternalRendering::WaitForGPU();
  }
  s.FramePending = false;
  for (Eye &eye : s.Eyes) {
    if (eye.Target)
      ExternalRendering::ReleaseTarget(eye.Target);
    if (eye.Swapchain) {
      auto queue = QueueLock();
      xrDestroySwapchain(eye.Swapchain);
    }
    eye = {};
  }
  // (the anchors' spaces go with the session; their uuids stay, to be found again)
  for (auto &[name, a] : Get().Anchors) {
    if (a.Space && s.Handle)
      xrDestroySpace((XrSpace)a.Space);
    a.Space = 0;
    a.Located = a.Querying = false;
  }
  s.AnchorCreates.clear();
  s.Anchors = s.AnchorsQueried = false;
  if (s.PassthroughLayer && s.DestroyPassthroughLayer)
    s.DestroyPassthroughLayer(s.PassthroughLayer);
  if (s.Passthrough && s.DestroyPassthrough)
    s.DestroyPassthrough(s.Passthrough);
  s.PassthroughLayer = XR_NULL_HANDLE;
  s.Passthrough = XR_NULL_HANDLE;
  s.PassthroughStarted = false;
  s.FrameMode = XRPassthroughMode::None;
  auto destroyTracker = s.HandTrackingExtension ? Proc<PFN_xrDestroyHandTrackerEXT>("xrDestroyHandTrackerEXT") : nullptr;
  for (HandIO &h : s.Hands) {
    if (h.Grip)
      xrDestroySpace(h.Grip);
    if (h.Aim)
      xrDestroySpace(h.Aim);
    if (h.Tracker && destroyTracker)
      destroyTracker(h.Tracker);
    h = {};
  }
  if (s.Actions)
    xrDestroyActionSet(s.Actions); // (and its actions)
  if (s.ViewSpace)
    xrDestroySpace(s.ViewSpace);
  if (s.AppSpace)
    xrDestroySpace(s.AppSpace);
  if (s.Handle) {
    auto queue = QueueLock();
    xrDestroySession(s.Handle);
  }
  s.Actions = XR_NULL_HANDLE;
  s.ViewSpace = s.AppSpace = XR_NULL_HANDLE;
  s.Handle = XR_NULL_HANDLE;
  s.System = XR_NULL_SYSTEM_ID;
  s.State = XR_SESSION_STATE_UNKNOWN;
  s.Running = s.Lost = false;
  State &st = Get();
  st.Running = st.Focused = false;
  st.Passthrough = st.PassthroughAvailable = XRPassthroughMode::None;
  for (HandState &h : st.Hands)
    h.Source = XRInputSource::None, h.Tracked = false, h.Profile.clear();
}

void DestroyAll() {
  if (s_Search.valid())
    s_Search.wait(); // (a search still running finishes first: it uses the instance)
  s_Search = {};
  if (s_XR) {
    DestroySession();
    if (s_XR->Instance)
      xrDestroyInstance(s_XR->Instance);
    delete s_XR;
    s_XR = nullptr;
  }
  delete s_Quiet; // (the terminal back, now the runtime's gone)
  s_Quiet = nullptr;
}

namespace {
// The runtime (once): an instance, with hand tracking when it has it.
bool CreateInstance() {
  SessionData &s = *s_XR;
#if defined(__ANDROID__)
  // Android's loader needs the app's Java VM and activity before anything else (it finds the
  // headset's runtime through Java).
  void *javaVM = nullptr, *activity = nullptr;
  if (android_app *app = Android::GetApp(); app && app->activity) {
    javaVM = app->activity->vm;
    activity = app->activity->clazz;
  } else {
    CE_CLI_ERROR("XR: the engine gave no Android context (the OpenXR loader needs it)");
    return false;
  }
  static bool s_LoaderReady = false;
  if (!s_LoaderReady) {
    PFN_xrInitializeLoaderKHR initializeLoader = nullptr;
    if (XR_FAILED(xrGetInstanceProcAddr(XR_NULL_HANDLE, "xrInitializeLoaderKHR",
                                        reinterpret_cast<PFN_xrVoidFunction *>(&initializeLoader))) ||
        !initializeLoader) {
      CE_CLI_ERROR("XR: this OpenXR loader can't start on Android (no xrInitializeLoaderKHR)");
      return false;
    }
    XrLoaderInitInfoAndroidKHR loaderInfo{XR_TYPE_LOADER_INIT_INFO_ANDROID_KHR};
    loaderInfo.applicationVM = javaVM;
    loaderInfo.applicationContext = activity;
    if (XR_FAILED(initializeLoader(reinterpret_cast<const XrLoaderInitInfoBaseHeaderKHR *>(&loaderInfo)))) {
      CE_CLI_ERROR("XR: the OpenXR loader didn't start");
      return false;
    }
    s_LoaderReady = true;
  }
#endif
  uint32_t count = 0;
  if (XR_FAILED(xrEnumerateInstanceExtensionProperties(nullptr, 0, &count, nullptr)))
    return false;
  std::vector<XrExtensionProperties> extensions(count, {XR_TYPE_EXTENSION_PROPERTIES});
  xrEnumerateInstanceExtensionProperties(nullptr, count, &count, extensions.data());
  auto has = [&](const char *name) {
    return std::any_of(extensions.begin(), extensions.end(), [&](const auto &e) { return std::strcmp(e.extensionName, name) == 0; });
  };
  if (!has(XR_KHR_VULKAN_ENABLE_EXTENSION_NAME)) {
    CE_CLI_ERROR("XR: the OpenXR runtime has no Vulkan support.");
    return false;
  }
  std::vector<const char *> enabled = {XR_KHR_VULKAN_ENABLE_EXTENSION_NAME};
#if defined(__ANDROID__)
  if (has(XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME))
    enabled.push_back(XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME);
#endif
  // Plain OpenXR for every headset; a Quest's own features only when the project targets one.
  const bool quest = IsQuest();
  s.HandTrackingExtension = has(XR_EXT_HAND_TRACKING_EXTENSION_NAME);
  if (s.HandTrackingExtension)
    enabled.push_back(XR_EXT_HAND_TRACKING_EXTENSION_NAME);
  s.PassthroughExtension = quest && has(XR_FB_PASSTHROUGH_EXTENSION_NAME);
  if (s.PassthroughExtension)
    enabled.push_back(XR_FB_PASSTHROUGH_EXTENSION_NAME);
  s.AnchorExtensions = quest && has(XR_FB_SPATIAL_ENTITY_EXTENSION_NAME) && has(XR_FB_SPATIAL_ENTITY_STORAGE_EXTENSION_NAME) &&
                       has(XR_FB_SPATIAL_ENTITY_QUERY_EXTENSION_NAME);
  if (s.AnchorExtensions) {
    if (has(XR_EXT_UUID_EXTENSION_NAME))
      enabled.push_back(XR_EXT_UUID_EXTENSION_NAME);
    enabled.push_back(XR_FB_SPATIAL_ENTITY_EXTENSION_NAME);
    enabled.push_back(XR_FB_SPATIAL_ENTITY_STORAGE_EXTENSION_NAME);
    enabled.push_back(XR_FB_SPATIAL_ENTITY_QUERY_EXTENSION_NAME);
  }

  XrInstanceCreateInfo create{XR_TYPE_INSTANCE_CREATE_INFO};
  std::strncpy(create.applicationInfo.applicationName, ProductName().c_str(), XR_MAX_APPLICATION_NAME_SIZE - 1);
  if (!create.applicationInfo.applicationName[0])
    std::strcpy(create.applicationInfo.applicationName, "CatEngine Game");
  std::strcpy(create.applicationInfo.engineName, "CatEngine");
  create.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);
  create.enabledExtensionCount = (uint32_t)enabled.size();
  create.enabledExtensionNames = enabled.data();
#if defined(__ANDROID__)
  XrInstanceCreateInfoAndroidKHR android{XR_TYPE_INSTANCE_CREATE_INFO_ANDROID_KHR};
  android.applicationVM = javaVM;
  android.applicationActivity = activity;
  if (has(XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME))
    create.next = &android;
#endif
  if (!s_Quiet)
    s_Quiet = new QuietRuntime;
  if (XR_FAILED(xrCreateInstance(&create, &s.Instance)))
    return false;
  XrInstanceProperties props{XR_TYPE_INSTANCE_PROPERTIES};
  xrGetInstanceProperties(s.Instance, &props);
  Get().RuntimeName = props.runtimeName;
  return true;
}

// A headset, if there is one now: the session, its spaces, swapchains, input and hand trackers.
SessionResult CreateSession(const XRRigComponent &rig) {
  SessionData &s = *s_XR;
  State &st = Get();
  VulkanContext &vk = VulkanContext::Get();

  if (s.System == XR_NULL_SYSTEM_ID) { // (the search found none, or none was made)
    XrSystemGetInfo systemInfo{XR_TYPE_SYSTEM_GET_INFO};
    systemInfo.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    if (XR_FAILED(xrGetSystem(s.Instance, &systemInfo, &s.System)))
      return SessionResult::NoHeadset; // (no headset yet: asked again later)
  }
  XrSystemHandTrackingPropertiesEXT handProps{XR_TYPE_SYSTEM_HAND_TRACKING_PROPERTIES_EXT};
  XrSystemPassthroughPropertiesFB passthroughProps{XR_TYPE_SYSTEM_PASSTHROUGH_PROPERTIES_FB};
  XrSystemSpatialEntityPropertiesFB anchorProps{XR_TYPE_SYSTEM_SPATIAL_ENTITY_PROPERTIES_FB};
  XrSystemProperties system{XR_TYPE_SYSTEM_PROPERTIES};
  {
    // (each extension's properties, where it's enabled)
    XrBaseOutStructure *last = reinterpret_cast<XrBaseOutStructure *>(&system);
    auto add = [&](auto &props) {
      last->next = reinterpret_cast<XrBaseOutStructure *>(&props);
      last = last->next;
    };
    if (s.HandTrackingExtension)
      add(handProps);
    if (s.PassthroughExtension)
      add(passthroughProps);
    if (s.AnchorExtensions)
      add(anchorProps);
  }
  xrGetSystemProperties(s.Instance, s.System, &system);
  st.SystemName = system.systemName;

  // Vulkan: the runtime must be asked what it needs before a session, and should use our GPU.
  auto getRequirements = Proc<PFN_xrGetVulkanGraphicsRequirementsKHR>("xrGetVulkanGraphicsRequirementsKHR");
  auto getDevice = Proc<PFN_xrGetVulkanGraphicsDeviceKHR>("xrGetVulkanGraphicsDeviceKHR");
  XrGraphicsRequirementsVulkanKHR requirements{XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN_KHR};
  if (!getRequirements || !Check(getRequirements(s.Instance, s.System, &requirements), "reading the runtime's Vulkan needs"))
    return SessionResult::Refused;
  VkPhysicalDevice wanted = VK_NULL_HANDLE;
  const XrResult device = getDevice ? getDevice(s.Instance, s.System, vk.GetInstance(), &wanted) : XR_ERROR_FUNCTION_UNSUPPORTED;
  if (XR_FAILED(device))
    CE_CLI_WARN("XR: the runtime couldn't say which GPU it wants ({}): the engine's Vulkan may lack what it needs.", (int)device);
  else if (wanted != vk.GetPhysicalDevice())
    CE_CLI_WARN("XR: the runtime wants a different GPU than the engine is using; the headset may stay dark.");

  XrGraphicsBindingVulkanKHR binding{XR_TYPE_GRAPHICS_BINDING_VULKAN_KHR};
  binding.instance = vk.GetInstance();
  binding.physicalDevice = vk.GetPhysicalDevice();
  binding.device = vk.GetDevice();
  binding.queueFamilyIndex = vk.GetQueueFamily();
  binding.queueIndex = 0;
  XrSessionCreateInfo sessionInfo{XR_TYPE_SESSION_CREATE_INFO};
  sessionInfo.next = &binding;
  sessionInfo.systemId = s.System;
  XrResult created;
  {
    auto queue = QueueLock();
    created = xrCreateSession(s.Instance, &sessionInfo, &s.Handle);
  }
  if (XR_FAILED(created)) {
    char text[XR_MAX_RESULT_STRING_SIZE] = "";
    xrResultToString(s.Instance, created, text);
    CE_CLI_ERROR("XR: {} refused the session ({}). {}", st.RuntimeName, text,
                   created == XR_ERROR_VALIDATION_FAILURE ? "The engine's Vulkan device lacks what the runtime needs: is the GPU the runtime uses the one CatEngine runs on?"
                                                          : "Restarting the runtime (SteamVR...) may help.");
    s.Handle = XR_NULL_HANDLE;
    return SessionResult::Refused;
  }

  // Spaces: the floor (or the head's start) as the rig's origin, and the head.
  uint32_t spaceCount = 0;
  xrEnumerateReferenceSpaces(s.Handle, 0, &spaceCount, nullptr);
  std::vector<XrReferenceSpaceType> spaces(spaceCount);
  xrEnumerateReferenceSpaces(s.Handle, spaceCount, &spaceCount, spaces.data());
  const bool hasStage = std::find(spaces.begin(), spaces.end(), XR_REFERENCE_SPACE_TYPE_STAGE) != spaces.end();
  XrReferenceSpaceCreateInfo spaceInfo{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
  spaceInfo.poseInReferenceSpace.orientation.w = 1.0f;
  spaceInfo.referenceSpaceType = rig.StandingSpace && hasStage ? XR_REFERENCE_SPACE_TYPE_STAGE : XR_REFERENCE_SPACE_TYPE_LOCAL;
  if (!Check(xrCreateReferenceSpace(s.Handle, &spaceInfo, &s.AppSpace), "creating the play space"))
    return SessionResult::Refused;
  spaceInfo.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
  xrCreateReferenceSpace(s.Handle, &spaceInfo, &s.ViewSpace);

  uint32_t blendCount = 0;
  xrEnumerateEnvironmentBlendModes(s.Instance, s.System, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 0, &blendCount, nullptr);
  std::vector<XrEnvironmentBlendMode> blends(blendCount);
  xrEnumerateEnvironmentBlendModes(s.Instance, s.System, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, blendCount, &blendCount, blends.data());
  auto hasBlend = [&](XrEnvironmentBlendMode m) { return std::find(blends.begin(), blends.end(), m) != blends.end(); };
  // Opaque normally (the game's own background); alpha blending when passthrough is on.
  s.BlendMode = hasBlend(XR_ENVIRONMENT_BLEND_MODE_OPAQUE) || blends.empty() ? XR_ENVIRONMENT_BLEND_MODE_OPAQUE : blends.front();
  s.AlphaBlend = hasBlend(XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND);

  // Meta's passthrough: made paused, started when the game wants it.
  if (s.PassthroughExtension && passthroughProps.supportsPassthrough) {
    s.CreatePassthrough = Proc<PFN_xrCreatePassthroughFB>("xrCreatePassthroughFB");
    s.DestroyPassthrough = Proc<PFN_xrDestroyPassthroughFB>("xrDestroyPassthroughFB");
    s.StartPassthrough = Proc<PFN_xrPassthroughStartFB>("xrPassthroughStartFB");
    s.PausePassthrough = Proc<PFN_xrPassthroughPauseFB>("xrPassthroughPauseFB");
    s.CreatePassthroughLayer = Proc<PFN_xrCreatePassthroughLayerFB>("xrCreatePassthroughLayerFB");
    s.DestroyPassthroughLayer = Proc<PFN_xrDestroyPassthroughLayerFB>("xrDestroyPassthroughLayerFB");
    s.ResumePassthroughLayer = Proc<PFN_xrPassthroughLayerResumeFB>("xrPassthroughLayerResumeFB");
    s.PausePassthroughLayer = Proc<PFN_xrPassthroughLayerPauseFB>("xrPassthroughLayerPauseFB");
    XrPassthroughCreateInfoFB info{XR_TYPE_PASSTHROUGH_CREATE_INFO_FB};
    if (s.CreatePassthrough && s.CreatePassthroughLayer &&
        Check(s.CreatePassthrough(s.Handle, &info, &s.Passthrough), "creating passthrough")) {
      XrPassthroughLayerCreateInfoFB layer{XR_TYPE_PASSTHROUGH_LAYER_CREATE_INFO_FB};
      layer.passthrough = s.Passthrough;
      layer.purpose = XR_PASSTHROUGH_LAYER_PURPOSE_RECONSTRUCTION_FB;
      if (!Check(s.CreatePassthroughLayer(s.Handle, &layer, &s.PassthroughLayer), "creating the passthrough layer"))
        s.PassthroughLayer = XR_NULL_HANDLE;
    }
  }
  // (a Standard HMD: none. A Quest: its layer, else the runtime's alpha blending, else a chroma
  // key for a streamer that swaps it for the cameras, like ALVR)
  st.PassthroughAvailable = !IsQuest()          ? XRPassthroughMode::None
                            : s.PassthroughLayer    ? XRPassthroughMode::Layer
                            : s.AlphaBlend          ? XRPassthroughMode::AlphaBlend
                            : rig.ChromaKeyPassthrough ? XRPassthroughMode::ChromaKey
                                                       : XRPassthroughMode::None;

  // Spatial anchors, where the headset keeps them.
  s.Anchors = s.AnchorExtensions && anchorProps.supportsSpatialEntity;
  if (s.Anchors) {
    s.CreateAnchor = Proc<PFN_xrCreateSpatialAnchorFB>("xrCreateSpatialAnchorFB");
    s.SetComponentStatus = Proc<PFN_xrSetSpaceComponentStatusFB>("xrSetSpaceComponentStatusFB");
    s.SaveSpace = Proc<PFN_xrSaveSpaceFB>("xrSaveSpaceFB");
    s.EraseSpace = Proc<PFN_xrEraseSpaceFB>("xrEraseSpaceFB");
    s.QuerySpaces = Proc<PFN_xrQuerySpacesFB>("xrQuerySpacesFB");
    s.RetrieveQuery = Proc<PFN_xrRetrieveSpaceQueryResultsFB>("xrRetrieveSpaceQueryResultsFB");
    s.Anchors = s.CreateAnchor && s.SetComponentStatus && s.SaveSpace && s.EraseSpace && s.QuerySpaces && s.RetrieveQuery;
  }
  st.Persistence = s.Anchors                       ? XRPersistence::SpatialAnchor
                   : rig.StandingSpace && hasStage ? XRPersistence::RoomSpace
                                                   : XRPersistence::None;

  // Each eye: a swapchain from the runtime, and a texture the scene renders into.
  uint32_t viewCount = 0;
  xrEnumerateViewConfigurationViews(s.Instance, s.System, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 0, &viewCount, nullptr);
  std::vector<XrViewConfigurationView> configs(viewCount, {XR_TYPE_VIEW_CONFIGURATION_VIEW});
  xrEnumerateViewConfigurationViews(s.Instance, s.System, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, viewCount, &viewCount, configs.data());
  if (viewCount != 2) {
    CE_CLI_ERROR("XR: expected two eyes, the headset has {} views.", viewCount);
    return SessionResult::Refused;
  }
  uint32_t formatCount = 0;
  xrEnumerateSwapchainFormats(s.Handle, 0, &formatCount, nullptr);
  std::vector<int64_t> formats(formatCount);
  xrEnumerateSwapchainFormats(s.Handle, formatCount, &formatCount, formats.data());
  int64_t format = formats.empty() ? VK_FORMAT_R8G8B8A8_SRGB : formats.front();
  for (int64_t preferred : {(int64_t)VK_FORMAT_R8G8B8A8_SRGB, (int64_t)VK_FORMAT_B8G8R8A8_SRGB, (int64_t)VK_FORMAT_R8G8B8A8_UNORM,
                            (int64_t)VK_FORMAT_B8G8R8A8_UNORM})
    if (std::find(formats.begin(), formats.end(), preferred) != formats.end()) {
      format = preferred;
      break;
    }
  const float scale = std::clamp(rig.ResolutionScale, 0.25f, 2.0f);
  for (int e = 0; e < 2; ++e) {
    Eye &eye = s.Eyes[e];
    eye.Width = std::max(16, (int)(configs[e].recommendedImageRectWidth * scale));
    eye.Height = std::max(16, (int)(configs[e].recommendedImageRectHeight * scale));
    XrSwapchainCreateInfo info{XR_TYPE_SWAPCHAIN_CREATE_INFO};
    info.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
    info.format = format;
    info.sampleCount = 1;
    info.width = (uint32_t)eye.Width;
    info.height = (uint32_t)eye.Height;
    info.faceCount = info.arraySize = info.mipCount = 1;
    XrResult made;
    {
      auto queue = QueueLock();
      made = xrCreateSwapchain(s.Handle, &info, &eye.Swapchain);
    }
    if (!Check(made, "creating an eye's swapchain"))
      return SessionResult::Refused;
    uint32_t imageCount = 0;
    xrEnumerateSwapchainImages(eye.Swapchain, 0, &imageCount, nullptr);
    eye.Images.assign(imageCount, {XR_TYPE_SWAPCHAIN_IMAGE_VULKAN_KHR});
    xrEnumerateSwapchainImages(eye.Swapchain, imageCount, &imageCount, (XrSwapchainImageBaseHeader *)eye.Images.data());
    eye.Target = ExternalRendering::CreateTarget((uint32_t)eye.Width, (uint32_t)eye.Height);
    if (!eye.Target) {
      CE_CLI_ERROR("XR: couldn't make a {}x{} render texture.", eye.Width, eye.Height);
      return SessionResult::Refused;
    }
  }
  if (!CreateInput())
    return SessionResult::Refused;

  // Hand tracking, where the headset does it.
  if (rig.HandTracking && s.HandTrackingExtension && handProps.supportsHandTracking) {
    auto createTracker = Proc<PFN_xrCreateHandTrackerEXT>("xrCreateHandTrackerEXT");
    s.LocateJoints = Proc<PFN_xrLocateHandJointsEXT>("xrLocateHandJointsEXT");
    for (int h = 0; h < 2 && createTracker; ++h) {
      XrHandTrackerCreateInfoEXT info{XR_TYPE_HAND_TRACKER_CREATE_INFO_EXT};
      info.hand = h == 0 ? XR_HAND_LEFT_EXT : XR_HAND_RIGHT_EXT;
      info.handJointSet = XR_HAND_JOINT_SET_DEFAULT_EXT;
      createTracker(s.Handle, &info, &s.Hands[h].Tracker);
    }
  }
  CE_CLI_INFO("XR: {} on {}, made for: {} ({}x{} per eye{}; passthrough: {}; saved places: {}). Put the headset on.",
               st.SystemName, st.RuntimeName, XRDeviceName(st.Device), s.Eyes[0].Width, s.Eyes[0].Height, s.Hands[0].Tracker ? ", hand tracking" : "",
               XRPassthroughModeName(st.PassthroughAvailable), XRPersistenceName(st.Persistence));
  return SessionResult::Created;
}

} // namespace
namespace {
// The runtime (made once) and a headset on it, if there is one now.
SearchResult Search() {
  SearchResult found;
  SessionData &s = *s_XR;
  found.Instance = s.Instance || CreateInstance();
  if (!found.Instance)
    return found;
  XrSystemGetInfo systemInfo{XR_TYPE_SYSTEM_GET_INFO};
  systemInfo.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
  found.Headset = XR_SUCCEEDED(xrGetSystem(s.Instance, &systemInfo, &s.System));
  if (!found.Headset)
    s.System = XR_NULL_SYSTEM_ID;
  return found;
}
} // namespace

bool IsSearching() { return s_Search.valid(); }

// Looks for the runtime and a headset (called every couple of seconds while there's no session;
// while a search runs on its thread, each call sees whether it's done).
void Connect(const XRRigComponent &rig) {
  if (RenderAPI::Get() != RenderAPI::API::Vulkan) {
    if (s_Status != Status::NoRuntime)
      CE_CLI_ERROR("XR: OpenXR needs the Vulkan renderer (Settings > Graphics).");
    s_Status = Status::NoRuntime;
    return;
  }
  if (!s_XR)
    s_XR = new SessionData();
  SearchResult found;
  if (kSearchOnAThread) {
    if (!s_Search.valid()) {
      s_Search = std::async(std::launch::async, Search);
      return;
    }
    if (s_Search.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
      return; // (still looking)
    found = s_Search.get();
  } else {
    found = Search();
  }
  if (!found.Instance) {
    if (s_Status != Status::NoRuntime)
      CE_CLI_WARN("XR: the OpenXR runtime (SteamVR, Monado, WiVRn...) didn't start, or there's none: playing "
                       "without a headset. (SteamVR: is the headset connected? Settings > XR > Runtime Log "
                       "shows its own log.)");
    s_Status = Status::NoRuntime;
    return;
  }
  if (!found.Headset) {
    if (s_Status != Status::NoHeadset)
      CE_CLI_INFO("XR: waiting for a headset on {} (it's picked up when it's on).", Get().RuntimeName);
    s_Status = Status::NoHeadset;
    return;
  }
  const SessionResult result = CreateSession(rig);
  if (result != SessionResult::Created) {
    DestroySession();
    const Status status = result == SessionResult::NoHeadset ? Status::NoHeadset : Status::Refused;
    if (status == Status::NoHeadset && s_Status != Status::NoHeadset)
      CE_CLI_INFO("XR: waiting for a headset on {} (it's picked up when it's on).", Get().RuntimeName);
    s_Status = status;
    return;
  }
  s_Status = Status::Connected;
}

namespace {
// Rendering both eyes from where the headset says they are.
void RenderEyesNow(Scene &scene, const glm::vec3 &origin, const glm::quat &rotation, const XRRigComponent &rig) {
  SessionData &s = *s_XR;
  XrViewLocateInfo locate{XR_TYPE_VIEW_LOCATE_INFO};
  locate.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
  locate.displayTime = s.DisplayTime;
  locate.space = s.AppSpace;
  XrViewState viewState{XR_TYPE_VIEW_STATE};
  uint32_t located = 0;
  if (XR_FAILED(xrLocateViews(s.Handle, &locate, &viewState, 2, &located, s.Views)) || located != 2 ||
      !(viewState.viewStateFlags & XR_VIEW_STATE_ORIENTATION_VALID_BIT))
    return;
  // (the scene's rendering stopped since: each eye's texture made again)
  for (Eye &eye : s.Eyes)
    if (!eye.Target && !(eye.Target = ExternalRendering::CreateTarget((uint32_t)eye.Width, (uint32_t)eye.Height)))
      return;
  // (The queue renders this same frame, while the scene plays: it isn't kept alive by it.)
  const Ref<Scene> context(&scene, [](Scene *) {});
  auto queue = QueueLock(); // (acquiring and waiting for the eyes' images)
  for (int e = 0; e < 2; ++e) {
    Eye &eye = s.Eyes[e];
    XrSwapchainImageAcquireInfo acquire{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
    uint32_t index = 0;
    if (XR_FAILED(xrAcquireSwapchainImage(eye.Swapchain, &acquire, &index)))
      return;
    eye.Acquired = true;
    XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    wait.timeout = XR_INFINITE_DURATION;
    if (XR_FAILED(xrWaitSwapchainImage(eye.Swapchain, &wait)))
      return;
    const XrPosef &pose = s.Views[e].pose;
    const glm::vec3 world = origin + rotation * glm::vec3(pose.position.x, pose.position.y, pose.position.z);
    const glm::quat look = rotation * glm::quat(pose.orientation.w, pose.orientation.x, pose.orientation.y, pose.orientation.z);
    const XrFovf &fov = s.Views[e].fov;
    s.FrameMode = Get().Passthrough;
    ExternalRendering::QueueRender(eye.Target, context, world, look, glm::vec4(fov.angleLeft, fov.angleRight, fov.angleUp, fov.angleDown),
                                   rig.NearClip, rig.FarClip);
    ExternalRendering::QueueCopyToVulkanImage(eye.Target, (uint64_t)eye.Images[index].image, (uint32_t)eye.Width, (uint32_t)eye.Height,
                                              VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    XrCompositionLayerProjectionView &view = s.LayerViews[e];
    view = {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW};
    view.pose = pose;
    view.fov = fov;
    view.subImage.swapchain = eye.Swapchain;
    view.subImage.imageRect = {{0, 0}, {eye.Width, eye.Height}};
  }
  s.Rendered = true;
}

} // namespace
void Vibrate() {
  State &st = Get();
  for (int h = 0; h < 2; ++h) {
    if (st.VibrateDuration[h] <= 0.0f || st.VibrateAmplitude[h] <= 0.0f)
      continue;
    if (s_XR && s_XR->Running && s_XR->Haptic && st.Hands[h].Source == XRInputSource::Controller) {
      XrHapticActionInfo info{XR_TYPE_HAPTIC_ACTION_INFO};
      info.action = s_XR->Haptic;
      info.subactionPath = s_XR->Hands[h].Path;
      XrHapticVibration vibration{XR_TYPE_HAPTIC_VIBRATION};
      vibration.amplitude = st.VibrateAmplitude[h];
      vibration.duration = (XrDuration)(st.VibrateDuration[h] * 1e9f);
      vibration.frequency = XR_FREQUENCY_UNSPECIFIED;
      xrApplyHapticFeedback(s_XR->Handle, &info, (const XrHapticBaseHeader *)&vibration);
    }
    st.VibrateAmplitude[h] = st.VibrateDuration[h] = 0.0f;
  }
}

// Passthrough on or off, as the game wants and the headset can.
void UpdatePassthrough(bool running) {
  State &st = Get();
  const XRPassthroughMode mode = running && st.PassthroughWanted ? st.PassthroughAvailable : XRPassthroughMode::None;
  if (s_XR && s_XR->PassthroughLayer) {
    SessionData &s = *s_XR;
    const bool on = mode == XRPassthroughMode::Layer;
    if (on && !s.PassthroughStarted) {
      s.PassthroughStarted = Check(s.StartPassthrough(s.Passthrough), "starting passthrough") &&
                             Check(s.ResumePassthroughLayer(s.PassthroughLayer), "showing passthrough");
    } else if (!on && s.PassthroughStarted) {
      s.PausePassthroughLayer(s.PassthroughLayer);
      s.PausePassthrough(s.Passthrough);
      s.PassthroughStarted = false;
    }
    if (on && !s.PassthroughStarted) {
      st.Passthrough = XRPassthroughMode::None;
      return;
    }
  }
  st.Passthrough = mode;
}

// ---- What XR.cpp runs ------------------------------------------------------------------------

bool HasSession() { return s_XR && s_XR->Handle; }
bool IsRunning() { return s_XR && s_XR->Running; }
Status GetStatus() { return s_Status; }
void ResetStatus() { s_Status = Status::Idle; }

void Poll() {
  if (!HasSession())
    return;
  EndPendingFrame(); // (last frame's, now the engine has submitted it)
  PollEvents();
  if (s_XR->Lost) {
    const bool instance = s_XR->InstanceLost;
    CE_CLI_WARN("XR: the headset went away; looking for it again.");
    if (instance)
      DestroyAll();
    else
      DestroySession();
    s_Status = Status::NoHeadset;
  }
}

bool BeginFrame(bool &shouldRender) {
  shouldRender = false;
  if (!IsRunning())
    return false;
  SessionData &s = *s_XR;
  State &st = Get();
  XrFrameWaitInfo wait{XR_TYPE_FRAME_WAIT_INFO};
  XrFrameState frame{XR_TYPE_FRAME_STATE};
  if (!Check(xrWaitFrame(s.Handle, &wait, &frame), "waiting for the frame"))
    return false;
  XrFrameBeginInfo begin{XR_TYPE_FRAME_BEGIN_INFO};
  XrResult begun;
  {
    auto queue = QueueLock();
    begun = xrBeginFrame(s.Handle, &begin);
  }
  if (!Check(begun, "beginning the frame"))
    return false;
  s.FramePending = true;
  s.DisplayTime = frame.predictedDisplayTime;
  st.Focused = s.State == XR_SESSION_STATE_FOCUSED;
  st.Head = Locate(s.ViewSpace, s.AppSpace, s.DisplayTime);
  ReadControllers();
  ReadHands();
  UpdateAnchors();
  shouldRender = frame.shouldRender;
  return true;
}

void RenderEyes(Scene &scene, const glm::vec3 &origin, const glm::quat &rotation, const XRRigComponent &rig) {
  if (s_XR && s_XR->Running && s_XR->FramePending)
    RenderEyesNow(scene, origin, rotation, rig);
}

void ReleaseEyeTargets() {
  if (!s_XR)
    return;
  // (rendered into this frame, or not at all: the frame ends without the eyes if they're gone)
  for (Eye &eye : s_XR->Eyes) {
    if (eye.Target)
      ExternalRendering::ReleaseTarget(eye.Target);
    eye.Target = 0;
  }
}

} // namespace CatEngine::XRDetail::Session
