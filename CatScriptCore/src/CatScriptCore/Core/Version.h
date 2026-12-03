#pragma once

// The script core's API version: what packages build against. A package's package.yaml names the
// lowest it needs (ScriptAPI: 2); the engine won't install one that needs more than this.
//   Raise it when something is added that packages can use; old packages keep working.
//   1: the first versioned API (components, audio, animation, UI, editor scripting)
//   2: graphics interop (Graphics, RenderTexture), package-declared link libraries
//   3: Draw (lines for the frame), UIPointer (rays at world-space UI)
//   4: OnDestroy when play stops / the object goes; HasComponent and Required for every component
//   5: Graphics::Finish (GPU work done before external images go)
//   6: Camera background_color (a see-through background for passthrough)
//   7: Application::GetPackageSetting (what a project chose for a package: Settings > <package>),
//      GetAssetsPath;
//      Editor::SetPackageSetting, OpenWindow, PushID / PopID; DynamicTexture
//   8: Input::GetTypedText, WasKeyTyped; UIPointer::GetPosition, Raycast
//   9: Input::CaptureKeyboard
//  10: Input::GetMouseWheel, SetCursorShape
//  11: the InputText component (UI); a call on a UI event can be passed the event's value;
//      Selectable::IsHovered, IsPressed, IsSelected
//  12: InputText::SetOnScreenKeyboard (presses on it don't end typing)
//  13: Application::GetAndroidContext (the Java VM and activity: OpenXR's Android loader)
//  14: Network (servers, clients, messages, spawning, owners: Core/Network.h)
//  15: Network stats overlay, GetClientStats, RunsServerCode / RunsClientCode;
//      Application::IsHeadless (dedicated servers)
//  16: Network prediction: Predicted authority, IsControlling, SendInput, ReceiveInput, PollCorrection;
//      RequestOwnership / ReleaseOwnership (Transferable objects)
//  17: RenderTexture::GetTexture (what it renders, on a surface: mirrors); the Avatar component
//      (full-body avatars posed from a head and two hands); render layers: Object::Get/SetRenderLayers,
//      Camera::culling_mask, RenderTexture::SetRenderLayers; NetworkObject (HasComponent)
//  18: XR built in (XR/XR.h: XR, XRAnchors, XRSimulator; the XR Rig, Grabbable, Locomotion, UI Pointer,
//      Hand Model and Avatar components): the OpenXR package's API, run by the engine
//  19: Database and Crypto (Core/Database.h: SQLite for game servers, password hashes),
//      Application::GetDataPath; Physics::OverlapCapsule / OverlapSphere / SphereCast (shape
//      queries); the MeshRenderer component (active, mesh, materials); Avatar::GetTracking;
//      InputText::password() (shown as *s); XRLocomotion::moveSpeed()
//  20: XRGrabbable::pinned() (held, placed by the script); the XR Grabbable's Physical hold
//  21: XR Grab Anchors (XRGrabAnchor, XRGripStrength); XRGrabbable two-handed, GetAnchor, GetGripStrength
//  22: XRLocomotion::turnMode() / snapAngle() / turnSpeed() (XRTurnMode); XR::Grab (into a hand);
//      the XR Rig's Physical Hands; held physical objects follow the hand exactly while touching
//      nothing (Physics: contacts tracked)
//  23: MeshRenderer::lod() / GetLodCount() (levels of detail, built by the engine), castShadows(),
//      culled() and GetBounds() (for a game's own culling); Graphics::QueueLock
//  24: Avatar::SetSize / GetSize (the person's size: the body scaled, sent with the tracking);
//      XRAvatar::Measure (height, and arms held out in a T); physical hands reach no further than
//      the player's own avatar's arms
#define CE_SCRIPT_API_VERSION 24
