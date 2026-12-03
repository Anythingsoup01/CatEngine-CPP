#pragma once

#include "CatScriptCore/Input/KeyCodes.h"
#include "CatScriptCore/Types/Vector.h"

#include <cstdint>
#include <string>
#include <ostream>

#ifdef __cplusplus
extern "C" {
#endif

#define CE_ADD_INTERNAL_CALL(name, ret, ...) \
    using name##_func_t = ret(*)(__VA_ARGS__); \
    extern __attribute__((visibility("default"))) name##_func_t name;

#define CE_INITIALIZE_INTERNAL_CALL(name) \
    __attribute__((visibility("default"))) name##_func_t name = nullptr;

CE_ADD_INTERNAL_CALL(Input_IsKeyPressed, bool, CatEngine::KeyCode);
CE_ADD_INTERNAL_CALL(Input_IsKeyReleased, bool, CatEngine::KeyCode);
CE_ADD_INTERNAL_CALL(Input_IsMouseButtonPressed, bool, int32_t);
CE_ADD_INTERNAL_CALL(Input_IsMouseButtonReleased, bool, int32_t);
CE_ADD_INTERNAL_CALL(Input_GetMousePosition, void, CatEngine::Vector2 *);
CE_ADD_INTERNAL_CALL(Input_GetMouseDelta, void, CatEngine::Vector2 *);
CE_ADD_INTERNAL_CALL(Input_SetCursorLocked, void, bool);
CE_ADD_INTERNAL_CALL(Input_IsCursorLocked, bool);
CE_ADD_INTERNAL_CALL(Input_SetCursorVisible, void, bool);
CE_ADD_INTERNAL_CALL(Input_IsCursorVisible, bool);
CE_ADD_INTERNAL_CALL(Input_GetTypedText, const char *);
CE_ADD_INTERNAL_CALL(Input_WasKeyTyped, bool, CatEngine::KeyCode);
CE_ADD_INTERNAL_CALL(Input_CaptureKeyboard, void);
CE_ADD_INTERNAL_CALL(Input_GetMouseWheel, void, CatEngine::Vector2 *);
CE_ADD_INTERNAL_CALL(Input_SetCursorShape, void, int32_t);

CE_ADD_INTERNAL_CALL(Object_HasComponent, bool, uint64_t, const char *);
CE_ADD_INTERNAL_CALL(Object_HasScript, bool, uint64_t, const char *);
CE_ADD_INTERNAL_CALL(Object_GetScript, void *, uint64_t, const char *);
CE_ADD_INTERNAL_CALL(Object_FindObjectByName, uint64_t, const char *);
CE_ADD_INTERNAL_CALL(Application_Quit, void);
CE_ADD_INTERNAL_CALL(Application_IsEditor, bool);
CE_ADD_INTERNAL_CALL(Application_IsPlaying, bool);
CE_ADD_INTERNAL_CALL(Application_IsHeadless, bool);
CE_ADD_INTERNAL_CALL(Application_GetScreenSize, void, CatEngine::Vector2 *);
CE_ADD_INTERNAL_CALL(Application_SetFullscreen, void, bool);
CE_ADD_INTERNAL_CALL(Application_IsFullscreen, bool);
CE_ADD_INTERNAL_CALL(Application_SetTitle, void, const char *);
CE_ADD_INTERNAL_CALL(Application_GetTime, float);
CE_ADD_INTERNAL_CALL(Application_GetFrameCount, int64_t);
CE_ADD_INTERNAL_CALL(Application_GetProductName, const char *);
CE_ADD_INTERNAL_CALL(Application_GetPackageSetting, const char *, const char *, const char *);
CE_ADD_INTERNAL_CALL(Application_GetAndroidContext, bool, void **, void **);
CE_ADD_INTERNAL_CALL(Application_GetAssetsPath, const char *);
CE_ADD_INTERNAL_CALL(Application_OpenURL, void, const char *);
CE_ADD_INTERNAL_CALL(Application_SetTargetFrameRate, void, int32_t);

// Network (script API 14)
CE_ADD_INTERNAL_CALL(Network_StartServer, bool, uint16_t, uint32_t);
CE_ADD_INTERNAL_CALL(Network_Connect, bool, const char *);
CE_ADD_INTERNAL_CALL(Network_Stop, void);
CE_ADD_INTERNAL_CALL(Network_GetMode, int32_t);
CE_ADD_INTERNAL_CALL(Network_IsConnected, bool);
CE_ADD_INTERNAL_CALL(Network_GetLocalClientID, uint32_t);
CE_ADD_INTERNAL_CALL(Network_GetClients, int32_t, uint32_t *, int32_t);
CE_ADD_INTERNAL_CALL(Network_Disconnect, void, uint32_t);
CE_ADD_INTERNAL_CALL(Network_SetTickRate, void, int32_t);
CE_ADD_INTERNAL_CALL(Network_GetTickRate, int32_t);
CE_ADD_INTERNAL_CALL(Network_PollEvent, bool, int32_t *, uint32_t *, const char **);
CE_ADD_INTERNAL_CALL(Network_Send, bool, uint32_t, const char *, const void *, uint64_t, bool);
CE_ADD_INTERNAL_CALL(Network_SendToAll, bool, const char *, const void *, uint64_t, bool, uint32_t);
CE_ADD_INTERNAL_CALL(Network_Receive, bool, uint32_t *, const char **, const void **, uint64_t *);
CE_ADD_INTERNAL_CALL(Network_Spawn, uint64_t, uint64_t, CatEngine::Vector3 *, CatEngine::Vector3 *, uint32_t);
CE_ADD_INTERNAL_CALL(Network_SetOwner, void, uint64_t, uint32_t);
CE_ADD_INTERNAL_CALL(Network_GetOwner, uint32_t, uint64_t);
CE_ADD_INTERNAL_CALL(Network_HasAuthority, bool, uint64_t);
CE_ADD_INTERNAL_CALL(Network_GetNetworkID, uint64_t, uint64_t);
CE_ADD_INTERNAL_CALL(Network_FindByNetworkID, uint64_t, uint64_t);
CE_ADD_INTERNAL_CALL(Network_GetStats, void, float *);
CE_ADD_INTERNAL_CALL(Network_GetClientStats, void, uint32_t, float *);
CE_ADD_INTERNAL_CALL(Network_SetStatsOverlay, void, bool);
CE_ADD_INTERNAL_CALL(Network_IsStatsOverlayVisible, bool);
CE_ADD_INTERNAL_CALL(Network_IsControlling, bool, uint64_t);
CE_ADD_INTERNAL_CALL(Network_RequestOwnership, bool, uint64_t, bool);
CE_ADD_INTERNAL_CALL(Network_SendInput, bool, uint64_t, const void *, uint64_t, float);
CE_ADD_INTERNAL_CALL(Network_ReceiveInput, bool, uint32_t *, uint64_t *, uint32_t *, float *, const void **, uint64_t *);
CE_ADD_INTERNAL_CALL(Network_PollCorrection, bool, uint64_t *, uint32_t *, int32_t *);
CE_ADD_INTERNAL_CALL(Network_GetCorrectionInput, bool, int32_t, uint32_t *, float *, const void **, uint64_t *);
CE_ADD_INTERNAL_CALL(Application_GetTargetFrameRate, int32_t);
CE_ADD_INTERNAL_CALL(SceneManager_LoadSceneByName, bool, const char *);
CE_ADD_INTERNAL_CALL(SceneManager_LoadSceneByIndex, bool, int32_t);
CE_ADD_INTERNAL_CALL(SceneManager_ReloadScene, bool);
CE_ADD_INTERNAL_CALL(SceneManager_IsLoading, bool);
CE_ADD_INTERNAL_CALL(SceneManager_GetActiveSceneName, const char *);
CE_ADD_INTERNAL_CALL(SceneManager_GetActiveSceneIndex, int32_t);
CE_ADD_INTERNAL_CALL(SceneManager_GetSceneCount, int32_t);
CE_ADD_INTERNAL_CALL(SceneManager_GetSceneName, const char *, int32_t);
CE_ADD_INTERNAL_CALL(Object_GetParent, uint64_t, uint64_t);
CE_ADD_INTERNAL_CALL(Object_GetChildCount, uint32_t, uint64_t);
CE_ADD_INTERNAL_CALL(Object_GetChild, uint64_t, uint64_t, uint32_t);
CE_ADD_INTERNAL_CALL(Object_SetParent, void, uint64_t, uint64_t);
CE_ADD_INTERNAL_CALL(Object_FindObjectsByName, uint32_t, const char *, uint64_t *, uint32_t);
CE_ADD_INTERNAL_CALL(Object_FindObjectsWithTag, uint32_t, const char *, uint64_t *, uint32_t);

CE_ADD_INTERNAL_CALL(Object_GetLayer, const char *, uint64_t);
CE_ADD_INTERNAL_CALL(Object_SetLayer, void, uint64_t, const char *);
CE_ADD_INTERNAL_CALL(Object_GetRenderLayers, uint32_t, uint64_t);
CE_ADD_INTERNAL_CALL(Object_SetRenderLayers, void, uint64_t, uint32_t, bool);

CE_ADD_INTERNAL_CALL(Object_GetTag, const char *, uint64_t);
CE_ADD_INTERNAL_CALL(Object_SetTag, void, uint64_t, const char *);

// Camera Internal Calls
CE_ADD_INTERNAL_CALL(Camera_GetSize, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(Camera_SetSize, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(Camera_GetFOV, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(Camera_SetFOV, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(Camera_GetNear, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(Camera_SetNear, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(Camera_GetAspect, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(Camera_SetAspect, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(Camera_GetFar, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(Camera_SetFar, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(Camera_SetOrthographic, void, uint64_t);
CE_ADD_INTERNAL_CALL(Camera_SetPerspective, void, uint64_t);
CE_ADD_INTERNAL_CALL(Camera_GetBackgroundColor, void, uint64_t, CatEngine::Vector4 *);
CE_ADD_INTERNAL_CALL(Camera_SetBackgroundColor, void, uint64_t, CatEngine::Vector4 *);
CE_ADD_INTERNAL_CALL(Camera_GetCullingMask, void, uint64_t, uint32_t *);
CE_ADD_INTERNAL_CALL(Camera_SetCullingMask, void, uint64_t, uint32_t *);

CE_ADD_INTERNAL_CALL(Rigidbody2D_ApplyForce, void, uint64_t, CatEngine::Vector2 *,
                     CatEngine::Vector2 *, bool);
CE_ADD_INTERNAL_CALL(Rigidbody2D_ApplyForceToCenter, void, uint64_t, CatEngine::Vector2 *,
                     bool);
CE_ADD_INTERNAL_CALL(Rigidbody2D_ApplyLinearImpulse, void, uint64_t, CatEngine::Vector2 *,
                     CatEngine::Vector2 *, bool);
CE_ADD_INTERNAL_CALL(Rigidbody2D_ApplyLinearImpulseToCenter, void, uint64_t,
                     CatEngine::Vector2 *, bool);

// Physics: the engines (switching while running, ones written in scripts), gravity, rays.
CE_ADD_INTERNAL_CALL(Physics_RegisterEngine, bool, const char *, void *);
CE_ADD_INTERNAL_CALL(Physics_UnregisterEngine, void, const char *);
CE_ADD_INTERNAL_CALL(Physics_SetEngine, bool, int32_t, const char *);
CE_ADD_INTERNAL_CALL(Physics_GetEngine, const char *, int32_t);
CE_ADD_INTERNAL_CALL(Physics_SetGravity, void, int32_t, CatEngine::Vector3 *);
CE_ADD_INTERNAL_CALL(Physics_GetGravity, void, int32_t, CatEngine::Vector3 *);
CE_ADD_INTERNAL_CALL(Physics_RayCast, bool, int32_t, CatEngine::Vector3 *, CatEngine::Vector3 *, uint64_t *, CatEngine::Vector3 *,
                     CatEngine::Vector3 *);
// Shape queries (API 19): `out` is Physics::ShapeHit[]
CE_ADD_INTERNAL_CALL(Physics_LayerIndex, int32_t, const char *)
CE_ADD_INTERNAL_CALL(Physics_Overlap, int32_t, CatEngine::Vector3 *, CatEngine::Vector3 *, float, uint64_t, bool, uint32_t, void *, int32_t)
CE_ADD_INTERNAL_CALL(Physics_SphereCast, bool, CatEngine::Vector3 *, CatEngine::Vector3 *, float, uint64_t, bool, uint32_t, void *)
CE_ADD_INTERNAL_CALL(Rigidbody3D_ApplyForce, void, uint64_t, CatEngine::Vector3 *, CatEngine::Vector3 *, bool);
CE_ADD_INTERNAL_CALL(Rigidbody3D_ApplyImpulse, void, uint64_t, CatEngine::Vector3 *, CatEngine::Vector3 *, bool);
CE_ADD_INTERNAL_CALL(Rigidbody3D_ApplyTorque, void, uint64_t, CatEngine::Vector3 *, bool);
CE_ADD_INTERNAL_CALL(Rigidbody3D_SetVelocity, void, uint64_t, CatEngine::Vector3 *, CatEngine::Vector3 *);
CE_ADD_INTERNAL_CALL(Rigidbody3D_GetVelocity, void, uint64_t, CatEngine::Vector3 *, CatEngine::Vector3 *);

// The 3D colliders' properties.
CE_ADD_INTERNAL_CALL(BoxCollider3D_GetSize, void, uint64_t, CatEngine::Vector3 *);
CE_ADD_INTERNAL_CALL(BoxCollider3D_SetSize, void, uint64_t, CatEngine::Vector3 *);
CE_ADD_INTERNAL_CALL(BoxCollider3D_GetRotation, void, uint64_t, CatEngine::Vector3 *);
CE_ADD_INTERNAL_CALL(BoxCollider3D_SetRotation, void, uint64_t, CatEngine::Vector3 *);
CE_ADD_INTERNAL_CALL(BoxCollider3D_GetOffset, void, uint64_t, CatEngine::Vector3 *);
CE_ADD_INTERNAL_CALL(BoxCollider3D_SetOffset, void, uint64_t, CatEngine::Vector3 *);
CE_ADD_INTERNAL_CALL(BoxCollider3D_GetIsTrigger, void, uint64_t, bool *);
CE_ADD_INTERNAL_CALL(BoxCollider3D_SetIsTrigger, void, uint64_t, bool *);
CE_ADD_INTERNAL_CALL(BoxCollider3D_GetDensity, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(BoxCollider3D_SetDensity, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(BoxCollider3D_GetFriction, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(BoxCollider3D_SetFriction, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(BoxCollider3D_GetRestitution, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(BoxCollider3D_SetRestitution, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(SphereCollider3D_GetRadius, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(SphereCollider3D_SetRadius, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(SphereCollider3D_GetOffset, void, uint64_t, CatEngine::Vector3 *);
CE_ADD_INTERNAL_CALL(SphereCollider3D_SetOffset, void, uint64_t, CatEngine::Vector3 *);
CE_ADD_INTERNAL_CALL(SphereCollider3D_GetIsTrigger, void, uint64_t, bool *);
CE_ADD_INTERNAL_CALL(SphereCollider3D_SetIsTrigger, void, uint64_t, bool *);
CE_ADD_INTERNAL_CALL(SphereCollider3D_GetDensity, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(SphereCollider3D_SetDensity, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(SphereCollider3D_GetFriction, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(SphereCollider3D_SetFriction, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(SphereCollider3D_GetRestitution, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(SphereCollider3D_SetRestitution, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(CapsuleCollider3D_GetRadius, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(CapsuleCollider3D_SetRadius, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(CapsuleCollider3D_GetHalfHeight, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(CapsuleCollider3D_SetHalfHeight, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(CapsuleCollider3D_GetOffset, void, uint64_t, CatEngine::Vector3 *);
CE_ADD_INTERNAL_CALL(CapsuleCollider3D_SetOffset, void, uint64_t, CatEngine::Vector3 *);
CE_ADD_INTERNAL_CALL(CapsuleCollider3D_GetIsTrigger, void, uint64_t, bool *);
CE_ADD_INTERNAL_CALL(CapsuleCollider3D_SetIsTrigger, void, uint64_t, bool *);
CE_ADD_INTERNAL_CALL(CapsuleCollider3D_GetDensity, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(CapsuleCollider3D_SetDensity, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(CapsuleCollider3D_GetFriction, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(CapsuleCollider3D_SetFriction, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(CapsuleCollider3D_GetRestitution, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(CapsuleCollider3D_SetRestitution, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(MeshCollider3D_GetConvex, void, uint64_t, bool *);
CE_ADD_INTERNAL_CALL(MeshCollider3D_SetConvex, void, uint64_t, bool *);
CE_ADD_INTERNAL_CALL(MeshCollider3D_GetOffset, void, uint64_t, CatEngine::Vector3 *);
CE_ADD_INTERNAL_CALL(MeshCollider3D_SetOffset, void, uint64_t, CatEngine::Vector3 *);
CE_ADD_INTERNAL_CALL(MeshCollider3D_GetIsTrigger, void, uint64_t, bool *);
CE_ADD_INTERNAL_CALL(MeshCollider3D_SetIsTrigger, void, uint64_t, bool *);
CE_ADD_INTERNAL_CALL(MeshCollider3D_GetDensity, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(MeshCollider3D_SetDensity, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(MeshCollider3D_GetFriction, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(MeshCollider3D_SetFriction, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(MeshCollider3D_GetRestitution, void, uint64_t, float *);
CE_ADD_INTERNAL_CALL(MeshCollider3D_SetRestitution, void, uint64_t, float *);



// Draw and UI pointer Internal Calls
CE_ADD_INTERNAL_CALL(Draw_Line, void, CatEngine::Vector3 *, CatEngine::Vector3 *, CatEngine::Vector4 *)
CE_ADD_INTERNAL_CALL(UIPointer_SetRay, void, CatEngine::Vector3 *, CatEngine::Vector3 *, bool, float)
CE_ADD_INTERNAL_CALL(UIPointer_GetHit, bool, uint64_t *, CatEngine::Vector3 *, float *)
CE_ADD_INTERNAL_CALL(UIPointer_GetPosition, bool, uint64_t, CatEngine::Vector2 *, CatEngine::Vector2 *)
CE_ADD_INTERNAL_CALL(UIPointer_Raycast, bool, CatEngine::Vector3 *, CatEngine::Vector3 *, float, uint64_t *, CatEngine::Vector3 *, float *)

// Graphics Internal Calls
namespace CatEngine { struct VulkanHandles; }
CE_ADD_INTERNAL_CALL(Graphics_GetAPI, int32_t)
CE_ADD_INTERNAL_CALL(Graphics_GetVulkanHandles, bool, CatEngine::VulkanHandles *)
CE_ADD_INTERNAL_CALL(Graphics_Finish, void)
CE_ADD_INTERNAL_CALL(Graphics_LockQueue, void)
CE_ADD_INTERNAL_CALL(Graphics_UnlockQueue, void)
CE_ADD_INTERNAL_CALL(RenderTexture_Create, uint32_t, uint32_t, uint32_t)
CE_ADD_INTERNAL_CALL(RenderTexture_Release, void, uint32_t)
CE_ADD_INTERNAL_CALL(DynamicTexture_Create, uint64_t, uint32_t, uint32_t)
CE_ADD_INTERNAL_CALL(DynamicTexture_SetPixels, bool, uint64_t, const void *, uint64_t)
CE_ADD_INTERNAL_CALL(DynamicTexture_Resize, bool, uint64_t, uint32_t, uint32_t)
CE_ADD_INTERNAL_CALL(DynamicTexture_Release, void, uint64_t)
CE_ADD_INTERNAL_CALL(RenderTexture_RenderScene, void, uint32_t, CatEngine::Vector3 *, CatEngine::Vector4 *, CatEngine::Vector4 *, float, float)
CE_ADD_INTERNAL_CALL(RenderTexture_CopyToVulkanImage, bool, uint32_t, uint64_t, uint32_t, uint32_t, int32_t)
CE_ADD_INTERNAL_CALL(RenderTexture_GetTexture, uint64_t, uint32_t)
CE_ADD_INTERNAL_CALL(RenderTexture_SetRenderLayers, void, uint32_t, uint32_t)

// Audio Internal Calls
CE_ADD_INTERNAL_CALL(AudioSource_GetClip, uint64_t, uint64_t)
CE_ADD_INTERNAL_CALL(AudioSource_SetClip, void, uint64_t, uint64_t)
CE_ADD_INTERNAL_CALL(AudioSource_GetTime, float, uint64_t)
CE_ADD_INTERNAL_CALL(Audio_PlayClip, void, uint64_t, const char *, float)
CE_ADD_INTERNAL_CALL(AudioClip_GetDuration, float, uint64_t)
CE_ADD_INTERNAL_CALL(AudioListener_GetActive, void, uint64_t, bool *)
CE_ADD_INTERNAL_CALL(AudioListener_SetActive, void, uint64_t, bool *)
CE_ADD_INTERNAL_CALL(AnimationClip_GetDuration, float, uint64_t)
CE_ADD_INTERNAL_CALL(AnimationClip_IsLooping, bool, uint64_t)
CE_ADD_INTERNAL_CALL(Avatar_SetTracking, void, uint64_t, CatEngine::Vector3 *, CatEngine::Vector3 *)
CE_ADD_INTERNAL_CALL(Avatar_SetTrackingFromObjects, void, uint64_t, uint64_t, uint64_t, uint64_t)
CE_ADD_INTERNAL_CALL(Avatar_SetGrip, void, uint64_t, float, float)
CE_ADD_INTERNAL_CALL(Avatar_IsTracked, bool, uint64_t)
CE_ADD_INTERNAL_CALL(Avatar_GetTracking, bool, uint64_t, int32_t, CatEngine::Vector3 *, CatEngine::Vector3 *, float *)
// XR (API 18): poses are XRPose (CatScriptCore/XR/XR.h)
CE_ADD_INTERNAL_CALL(XR_GetFlags, int32_t)
CE_ADD_INTERNAL_CALL(XR_GetName, const char *, int32_t)
CE_ADD_INTERNAL_CALL(XR_GetRig, uint64_t)
CE_ADD_INTERNAL_CALL(XR_GetPose, void, int32_t, int32_t, int32_t, void *)
CE_ADD_INTERNAL_CALL(XR_ToWorld, void, const void *, void *)
CE_ADD_INTERNAL_CALL(XR_GetRigTransform, bool, CatEngine::Vector3 *, CatEngine::Vector4 *)
CE_ADD_INTERNAL_CALL(XR_GetHandVelocity, void, int32_t, CatEngine::Vector3 *)
CE_ADD_INTERNAL_CALL(XR_GetHandInt, int32_t, int32_t, int32_t, int32_t)
CE_ADD_INTERNAL_CALL(XR_GetHandFloat, float, int32_t, int32_t, int32_t)
CE_ADD_INTERNAL_CALL(XR_GetThumbstick, void, int32_t, CatEngine::Vector2 *)
CE_ADD_INTERNAL_CALL(XR_GetButton, bool, int32_t, int32_t, int32_t)
CE_ADD_INTERNAL_CALL(XR_GetControllerProfile, const char *, int32_t)
CE_ADD_INTERNAL_CALL(XR_GetHeld, uint64_t, int32_t)
CE_ADD_INTERNAL_CALL(XR_Grab, bool, int32_t, uint64_t, uint64_t)
CE_ADD_INTERNAL_CALL(XR_Vibrate, void, int32_t, float, float)
CE_ADD_INTERNAL_CALL(XR_SetTouchOnly, void, uint64_t, bool)
CE_ADD_INTERNAL_CALL(XR_IsTouchOnly, bool, uint64_t)
CE_ADD_INTERNAL_CALL(XR_SetPassthrough, void, bool)
CE_ADD_INTERNAL_CALL(XRAnchors_Save, void, const char *, const void *)
CE_ADD_INTERNAL_CALL(XRAnchors_Get, bool, const char *, void *)
CE_ADD_INTERNAL_CALL(XRAnchors_Query, bool, const char *, int32_t)
CE_ADD_INTERNAL_CALL(XRAnchors_Erase, void, const char *)
CE_ADD_INTERNAL_CALL(XRSimulator_SetPose, void, int32_t, int32_t, const void *, const void *)
CE_ADD_INTERNAL_CALL(XRSimulator_SetValue, void, int32_t, int32_t, float, float)
CE_ADD_INTERNAL_CALL(XRSimulator_SetButton, void, int32_t, int32_t, bool)
CE_ADD_INTERNAL_CALL(XRSimulator_SetHandTracking, void, int32_t, bool, const float *, float, int32_t)
CE_ADD_INTERNAL_CALL(XRSimulator_Release, void)
CE_ADD_INTERNAL_CALL(XRGrabbable_GetHeldBy, int32_t, uint64_t)
CE_ADD_INTERNAL_CALL(XRGrabbable_GetPinned, void, uint64_t, bool *)
CE_ADD_INTERNAL_CALL(XRGrabbable_SetPinned, void, uint64_t, bool *)
CE_ADD_INTERNAL_CALL(XRGrabbable_GetSecondHand, int32_t, uint64_t)
CE_ADD_INTERNAL_CALL(XRGrabbable_GetAnchor, uint64_t, uint64_t, int32_t)
CE_ADD_INTERNAL_CALL(XRGrabbable_GetGripStrength, int32_t, uint64_t)
CE_ADD_INTERNAL_CALL(XRGrabAnchor_GetStrength, void, uint64_t, int32_t *)
CE_ADD_INTERNAL_CALL(XRGrabAnchor_SetStrength, void, uint64_t, int32_t *)
CE_ADD_INTERNAL_CALL(XRGrabAnchor_GetLength, void, uint64_t, float *)
CE_ADD_INTERNAL_CALL(XRGrabAnchor_SetLength, void, uint64_t, float *)
CE_ADD_INTERNAL_CALL(XRGrabAnchor_GetRadius, void, uint64_t, float *)
CE_ADD_INTERNAL_CALL(XRGrabAnchor_SetRadius, void, uint64_t, float *)
CE_ADD_INTERNAL_CALL(XRGrabAnchor_GetHand, void, uint64_t, int32_t *)
CE_ADD_INTERNAL_CALL(XRGrabAnchor_SetHand, void, uint64_t, int32_t *)
CE_ADD_INTERNAL_CALL(XRLocomotion_GetMoveSpeed, void, uint64_t, float *)
CE_ADD_INTERNAL_CALL(XRLocomotion_SetMoveSpeed, void, uint64_t, float *)
CE_ADD_INTERNAL_CALL(XRLocomotion_GetTurnMode, void, uint64_t, int32_t *)
CE_ADD_INTERNAL_CALL(XRLocomotion_SetTurnMode, void, uint64_t, int32_t *)
CE_ADD_INTERNAL_CALL(XRLocomotion_GetSnapAngle, void, uint64_t, float *)
CE_ADD_INTERNAL_CALL(XRLocomotion_SetSnapAngle, void, uint64_t, float *)
CE_ADD_INTERNAL_CALL(XRLocomotion_GetTurnSpeed, void, uint64_t, float *)
CE_ADD_INTERNAL_CALL(XRLocomotion_SetTurnSpeed, void, uint64_t, float *)
CE_ADD_INTERNAL_CALL(XRAvatar_IsDriving, bool, uint64_t)
// Databases, passwords, the data folder (API 19): Core/Database.h
CE_ADD_INTERNAL_CALL(Database_Open, uint32_t, const char *)
CE_ADD_INTERNAL_CALL(Database_Close, void, uint32_t)
CE_ADD_INTERNAL_CALL(Database_Prepare, uint32_t, uint32_t, const char *)
CE_ADD_INTERNAL_CALL(Database_Bind, bool, uint32_t, int32_t, int32_t, int64_t, double, const uint8_t *, int32_t)
CE_ADD_INTERNAL_CALL(Database_Step, int32_t, uint32_t)
CE_ADD_INTERNAL_CALL(Database_Reset, bool, uint32_t)
CE_ADD_INTERNAL_CALL(Database_Finalize, void, uint32_t)
CE_ADD_INTERNAL_CALL(Database_ColumnCount, int32_t, uint32_t)
CE_ADD_INTERNAL_CALL(Database_ColumnName, const char *, uint32_t, int32_t)
CE_ADD_INTERNAL_CALL(Database_ColumnType, int32_t, uint32_t, int32_t)
CE_ADD_INTERNAL_CALL(Database_ColumnInteger, int64_t, uint32_t, int32_t)
CE_ADD_INTERNAL_CALL(Database_ColumnReal, double, uint32_t, int32_t)
CE_ADD_INTERNAL_CALL(Database_ColumnBytes, int32_t, uint32_t, int32_t, const uint8_t **)
CE_ADD_INTERNAL_CALL(Database_GetInfo, int64_t, uint32_t, int32_t)
CE_ADD_INTERNAL_CALL(Database_LastError, const char *, uint32_t)
CE_ADD_INTERNAL_CALL(Crypto_HashPassword, const char *, const char *)
CE_ADD_INTERNAL_CALL(Crypto_VerifyPassword, bool, const char *, const char *)
CE_ADD_INTERNAL_CALL(Crypto_RandomBytes, bool, uint8_t *, int32_t)
CE_ADD_INTERNAL_CALL(Application_GetDataPath, const char *)
CE_ADD_INTERNAL_CALL(Animator_SetFloat, void, uint64_t, const char *, float)
CE_ADD_INTERNAL_CALL(Animator_SetTrigger, void, uint64_t, const char *, bool)
CE_ADD_INTERNAL_CALL(Animator_GetFloat, float, uint64_t, const char *)
CE_ADD_INTERNAL_CALL(Animator_Play, void, uint64_t, const char *, float)
CE_ADD_INTERNAL_CALL(Animator_IsInState, bool, uint64_t, const char *)
CE_ADD_INTERNAL_CALL(Animator_GetStateName, const char *, uint64_t)
CE_ADD_INTERNAL_CALL(Animator_GetStateTime, float, uint64_t)
CE_ADD_INTERNAL_CALL(Animator_IsInTransition, bool, uint64_t)
CE_ADD_INTERNAL_CALL(Animator_GetSpeed, void, uint64_t, float *)
CE_ADD_INTERNAL_CALL(Animator_SetSpeed, void, uint64_t, float *)
CE_ADD_INTERNAL_CALL(Animator_GetController, uint64_t, uint64_t)
CE_ADD_INTERNAL_CALL(Animator_SetController, void, uint64_t, uint64_t)
CE_ADD_INTERNAL_CALL(AudioSource_Play, void, uint64_t)
CE_ADD_INTERNAL_CALL(AudioSource_Pause, void, uint64_t)
CE_ADD_INTERNAL_CALL(AudioSource_Stop, void, uint64_t)
CE_ADD_INTERNAL_CALL(AudioSource_IsPlaying, bool, uint64_t)
CE_ADD_INTERNAL_CALL(AudioSource_PlayOneShot, void, uint64_t, float)
CE_ADD_INTERNAL_CALL(AudioSource_GetVolume, void, uint64_t, float *)
CE_ADD_INTERNAL_CALL(AudioSource_SetVolume, void, uint64_t, float *)
CE_ADD_INTERNAL_CALL(AudioSource_GetPitch, void, uint64_t, float *)
CE_ADD_INTERNAL_CALL(AudioSource_SetPitch, void, uint64_t, float *)
CE_ADD_INTERNAL_CALL(AudioSource_GetLoop, void, uint64_t, bool *)
CE_ADD_INTERNAL_CALL(AudioSource_SetLoop, void, uint64_t, bool *)
CE_ADD_INTERNAL_CALL(Audio_SetBusVolume, void, const char *, float)
CE_ADD_INTERNAL_CALL(Audio_GetBusVolume, float, const char *)
CE_ADD_INTERNAL_CALL(Audio_SetBusMute, void, const char *, bool)

// BoxCollider2D Internal Calls
CE_ADD_INTERNAL_CALL(BoxCollider2D_GetOffset, void, uint64_t, CatEngine::Vector2*)
CE_ADD_INTERNAL_CALL(BoxCollider2D_SetOffset, void, uint64_t, CatEngine::Vector2*)
CE_ADD_INTERNAL_CALL(BoxCollider2D_GetSize, void, uint64_t, CatEngine::Vector2*)
CE_ADD_INTERNAL_CALL(BoxCollider2D_SetSize, void, uint64_t, CatEngine::Vector2*)
CE_ADD_INTERNAL_CALL(BoxCollider2D_GetRotation, void, uint64_t, float*)
CE_ADD_INTERNAL_CALL(BoxCollider2D_SetRotation, void, uint64_t, float*)
CE_ADD_INTERNAL_CALL(BoxCollider2D_GetDensity, void, uint64_t, float*)
CE_ADD_INTERNAL_CALL(BoxCollider2D_SetDensity, void, uint64_t, float*)
CE_ADD_INTERNAL_CALL(BoxCollider2D_GetFriction, void, uint64_t, float*)
CE_ADD_INTERNAL_CALL(BoxCollider2D_SetFriction, void, uint64_t, float*)
CE_ADD_INTERNAL_CALL(BoxCollider2D_GetRestitution, void, uint64_t, float*)
CE_ADD_INTERNAL_CALL(BoxCollider2D_SetRestitution, void, uint64_t, float*)
CE_ADD_INTERNAL_CALL(BoxCollider2D_GetRestitutionThreshold, void, uint64_t, float*)
CE_ADD_INTERNAL_CALL(BoxCollider2D_SetRestitutionThreshold, void, uint64_t, float*)

// CircleCollider2D Internal Calls
CE_ADD_INTERNAL_CALL(CircleCollider2D_GetOffset, void, uint64_t, CatEngine::Vector2*)
CE_ADD_INTERNAL_CALL(CircleCollider2D_SetOffset, void, uint64_t, CatEngine::Vector2*)
CE_ADD_INTERNAL_CALL(CircleCollider2D_GetRadius, void, uint64_t, float*)
CE_ADD_INTERNAL_CALL(CircleCollider2D_SetRadius, void, uint64_t, float*)
CE_ADD_INTERNAL_CALL(CircleCollider2D_GetDensity, void, uint64_t, float*)
CE_ADD_INTERNAL_CALL(CircleCollider2D_SetDensity, void, uint64_t, float*)
CE_ADD_INTERNAL_CALL(CircleCollider2D_GetFriction, void, uint64_t, float*)
CE_ADD_INTERNAL_CALL(CircleCollider2D_SetFriction, void, uint64_t, float*)
CE_ADD_INTERNAL_CALL(CircleCollider2D_GetRestitution, void, uint64_t, float*)
CE_ADD_INTERNAL_CALL(CircleCollider2D_SetRestitution, void, uint64_t, float*)
CE_ADD_INTERNAL_CALL(CircleCollider2D_GetRestitutionThreshold, void, uint64_t, float*)
CE_ADD_INTERNAL_CALL(CircleCollider2D_SetRestitutionThreshold, void, uint64_t, float*)

CE_ADD_INTERNAL_CALL(Transform_GetPosition, void, uint64_t, CatEngine::Vector3 *);
CE_ADD_INTERNAL_CALL(Transform_SetPosition, void, uint64_t, CatEngine::Vector3 *);
CE_ADD_INTERNAL_CALL(Transform_GetRotation, void, uint64_t, CatEngine::Vector3 *);
CE_ADD_INTERNAL_CALL(Transform_SetRotation, void, uint64_t, CatEngine::Vector3 *);
CE_ADD_INTERNAL_CALL(Transform_GetScale, void, uint64_t, CatEngine::Vector3 *);
CE_ADD_INTERNAL_CALL(Transform_SetScale, void, uint64_t, CatEngine::Vector3 *);

CE_ADD_INTERNAL_CALL(Transform_GetLocalPosition, void, uint64_t, CatEngine::Vector3 *);
CE_ADD_INTERNAL_CALL(Transform_SetLocalPosition, void, uint64_t, CatEngine::Vector3 *);
CE_ADD_INTERNAL_CALL(Transform_GetLocalRotation, void, uint64_t, CatEngine::Vector3 *);
CE_ADD_INTERNAL_CALL(Transform_SetLocalRotation, void, uint64_t, CatEngine::Vector3 *);
CE_ADD_INTERNAL_CALL(Transform_GetLocalScale, void, uint64_t, CatEngine::Vector3 *);
CE_ADD_INTERNAL_CALL(Transform_SetLocalScale, void, uint64_t, CatEngine::Vector3 *);

// Sprite Renderer Internal Calls
CE_ADD_INTERNAL_CALL(SpriteRenderer_GetColor, void, uint64_t, CatEngine::Vector4 *);
// Mesh Renderer (API 19)
CE_ADD_INTERNAL_CALL(MeshRenderer_GetActive, void, uint64_t, bool *)
CE_ADD_INTERNAL_CALL(MeshRenderer_SetActive, void, uint64_t, bool *)
CE_ADD_INTERNAL_CALL(MeshRenderer_GetMesh, void, uint64_t, uint64_t *)
CE_ADD_INTERNAL_CALL(MeshRenderer_SetMesh, void, uint64_t, uint64_t *)
CE_ADD_INTERNAL_CALL(MeshRenderer_GetMaterial, uint64_t, uint64_t, int32_t)
CE_ADD_INTERNAL_CALL(MeshRenderer_SetMaterial, void, uint64_t, int32_t, uint64_t)
CE_ADD_INTERNAL_CALL(MeshRenderer_GetMaterialCount, int32_t, uint64_t)
CE_ADD_INTERNAL_CALL(MeshRenderer_GetLod, void, uint64_t, int32_t *)
CE_ADD_INTERNAL_CALL(MeshRenderer_SetLod, void, uint64_t, int32_t *)
CE_ADD_INTERNAL_CALL(MeshRenderer_GetCastShadows, void, uint64_t, bool *)
CE_ADD_INTERNAL_CALL(MeshRenderer_SetCastShadows, void, uint64_t, bool *)
CE_ADD_INTERNAL_CALL(MeshRenderer_GetCulled, void, uint64_t, bool *)
CE_ADD_INTERNAL_CALL(MeshRenderer_SetCulled, void, uint64_t, bool *)
CE_ADD_INTERNAL_CALL(MeshRenderer_GetLodCount, int32_t, uint64_t)
CE_ADD_INTERNAL_CALL(MeshRenderer_GetBounds, bool, uint64_t, CatEngine::Vector3 *, CatEngine::Vector3 *)
CE_ADD_INTERNAL_CALL(Avatar_SetSize, void, uint64_t, float, float)
CE_ADD_INTERNAL_CALL(Avatar_GetSize, bool, uint64_t, float *, float *)
CE_ADD_INTERNAL_CALL(XRAvatar_Measure, bool, uint64_t, float *, float *, bool *)
CE_ADD_INTERNAL_CALL(SpriteRenderer_SetColor, void, uint64_t, CatEngine::Vector4 *);
CE_ADD_INTERNAL_CALL(SpriteRenderer_GetTextureID, void, uint64_t, uint64_t *);
CE_ADD_INTERNAL_CALL(SpriteRenderer_SetTextureID, void, uint64_t, uint64_t *);

// Circle Renderer Internal Calls
CE_ADD_INTERNAL_CALL(CircleRenderer_GetColor, void, uint64_t, CatEngine::Vector4 *);
CE_ADD_INTERNAL_CALL(CircleRenderer_SetColor, void, uint64_t, CatEngine::Vector4 *);
CE_ADD_INTERNAL_CALL(CircleRenderer_GetThickness, void, uint64_t, float*)
CE_ADD_INTERNAL_CALL(CircleRenderer_SetThickness, void, uint64_t, float*)
CE_ADD_INTERNAL_CALL(CircleRenderer_GetFade, void, uint64_t, float*)
CE_ADD_INTERNAL_CALL(CircleRenderer_SetFade, void, uint64_t, float*)

// Editor Commands
CE_ADD_INTERNAL_CALL(Editor_ConsoleLog, void, int, const char *);

// Scene Commands
CE_ADD_INTERNAL_CALL(Scene_InstantiatePrefab, void, uint64_t, uint64_t *);
CE_ADD_INTERNAL_CALL(Scene_DestroyObject, void, uint64_t);
CE_ADD_INTERNAL_CALL(Scene_FindObjectsWithScript, int32_t, const char *, uint64_t *, int32_t);

// UI components and Object extras (generated)
#include "UIInternalCalls.h"

// The editor API (CatEngine::Editor / Gizmos / Handles)
#include "EditorInternalCalls.h"

#ifdef __cplusplus
}
#endif

