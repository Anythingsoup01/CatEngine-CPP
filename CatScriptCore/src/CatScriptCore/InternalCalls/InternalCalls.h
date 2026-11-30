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

CE_ADD_INTERNAL_CALL(Object_HasComponent, bool, uint64_t, const char *);
CE_ADD_INTERNAL_CALL(Object_HasScript, bool, uint64_t, const char *);
CE_ADD_INTERNAL_CALL(Object_GetScript, void *, uint64_t, const char *);
CE_ADD_INTERNAL_CALL(Object_FindObjectByName, uint64_t, const char *);

CE_ADD_INTERNAL_CALL(Object_GetLayer, const char *, uint64_t);
CE_ADD_INTERNAL_CALL(Object_SetLayer, void, uint64_t, const char *);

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

CE_ADD_INTERNAL_CALL(Rigidbody2D_ApplyForce, void, uint64_t, CatEngine::Vector2 *,
                     CatEngine::Vector2 *, bool);
CE_ADD_INTERNAL_CALL(Rigidbody2D_ApplyForceToCenter, void, uint64_t, CatEngine::Vector2 *,
                     bool);
CE_ADD_INTERNAL_CALL(Rigidbody2D_ApplyLinearImpulse, void, uint64_t, CatEngine::Vector2 *,
                     CatEngine::Vector2 *, bool);
CE_ADD_INTERNAL_CALL(Rigidbody2D_ApplyLinearImpulseToCenter, void, uint64_t,
                     CatEngine::Vector2 *, bool);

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

