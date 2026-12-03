#pragma once

#include "CatEngine/Scene/Entity.h"
namespace CatEngine {

bool DrawComponentsHelper(Entity selection);

// The keys of the entity's reorderable components ("SpriteRenderer", "Scripts"...) in inspector
// order. Transform / RectTransform aren't included: they always come first.
std::vector<const char *> GetComponentKeysInOrder(Entity selection);

bool DrawTransformComponent(Entity selection);
bool DrawSpriteRendererComponent(Entity selection);
bool DrawCircleRendererComponent(Entity selection);
// An asset field: pick from `builtins` then the project's assets of `type`, take a drop from the
// Assets panel, clear with x. True when it changed.
bool DrawAssetSlot(const char *label, const char *tooltip, AssetHandle &handle, AssetType type,
                   const std::vector<std::pair<std::string, AssetHandle>> &builtins, const char *noneLabel);
bool DrawMeshRendererComponent(Entity selection);
bool DrawDirectionalLightComponent(Entity selection);
bool DrawPointLightComponent(Entity selection);
bool DrawSpotLightComponent(Entity selection);
bool DrawCameraComponent(Entity selection);
bool DrawRigidbody2DComponent(Entity selection);
bool DrawBoxCollider2DComponent(Entity selection);
bool DrawCircleCollider2DComponent(Entity selection);
bool DrawRigidbody3DComponent(Entity selection);
bool DrawBoxCollider3DComponent(Entity selection);
bool DrawSphereCollider3DComponent(Entity selection);
bool DrawCapsuleCollider3DComponent(Entity selection);
bool DrawMeshCollider3DComponent(Entity selection);
bool DrawScriptComponent(Entity selection);

bool DrawCanvasComponent(Entity selection);
bool DrawCanvasGroupComponent(Entity selection);
bool DrawGridLayoutComponent(Entity selection);
bool DrawAudioSourceComponent(Entity selection);
bool DrawAudioListenerComponent(Entity selection);
bool DrawNetworkObjectComponent(Entity selection);
bool DrawAvatarComponent(Entity selection);
bool DrawXRRigComponent(Entity selection);
bool DrawXRGrabbableComponent(Entity selection);
bool DrawXRGrabAnchorComponent(Entity selection);
bool DrawXRLocomotionComponent(Entity selection);
bool DrawXRUIPointerComponent(Entity selection);
bool DrawXRHandModelComponent(Entity selection);
bool DrawXRAvatarComponent(Entity selection);
bool DrawAnimatorComponent(Entity selection);
bool DrawPanelComponent(Entity selection);
bool DrawTextComponent(Entity selection);
bool DrawSliderComponent(Entity selection);
bool DrawDropdownComponent(Entity selection);
bool DrawInputTextComponent(Entity selection);
bool DrawButtonComponent(Entity selection);
bool DrawRectTransformComponent(Entity selection);
bool DrawSelectableComponent(Entity selection);
bool DrawEventListenerComponent(Entity selection);

}
