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
bool DrawMeshRendererComponent(Entity selection);
bool DrawDirectionalLightComponent(Entity selection);
bool DrawPointLightComponent(Entity selection);
bool DrawCameraComponent(Entity selection);
bool DrawRigidbody2DComponent(Entity selection);
bool DrawBoxCollider2DComponent(Entity selection);
bool DrawCircleCollider2DComponent(Entity selection);
bool DrawScriptComponent(Entity selection);

bool DrawCanvasComponent(Entity selection);
bool DrawCanvasGroupComponent(Entity selection);
bool DrawPanelComponent(Entity selection);
bool DrawTextComponent(Entity selection);
bool DrawSliderComponent(Entity selection);
bool DrawDropdownComponent(Entity selection);
bool DrawButtonComponent(Entity selection);
bool DrawRectTransformComponent(Entity selection);
bool DrawSelectableComponent(Entity selection);
bool DrawEventListenerComponent(Entity selection);

}
