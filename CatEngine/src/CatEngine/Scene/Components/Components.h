#pragma once

#include "2D/CircleRenderer.h"
#include "2D/SpriteRenderer.h"

#include "3D/Lights.h"
#include "3D/MeshRenderer.h"
#include "3D/TransformComponent.h"

#include "Asset/PrefabLink.h"

#include "Renderer/CameraComponent.h"

#include "Physics/BoxCollider2D.h"
#include "Physics/CircleCollider2D.h"
#include "Physics/Rigidbody2D.h"
#include "Physics/Physics3D.h"

#include "Required/InformationComponents.h"
#include "Required/RelationshipComponent.h" // IWYU pragma: keep

#include "Scripting/ScriptComponentContainer.h"

#include "UI/ButtonComponent.h"
#include "UI/CanvasComponent.h"
#include "UI/CanvasGroupComponent.h"
#include "UI/GridLayoutComponent.h"
#include "Audio/AudioComponents.h"
#include "Network/NetworkObjectComponent.h"
#include "Avatar/AvatarComponent.h"
#include "XR/XRComponents.h"
#include "Animation/AnimatorComponent.h"
#include "UI/EventListenerComponent.h"
#include "UI/PanelComponent.h"
#include "UI/RectTransformComponent.h"
#include "UI/SelectableComponent.h"
#include "UI/TextComponent.h"
#include "UI/SliderComponent.h"
#include "UI/DropdownComponent.h"
#include "UI/InputTextComponent.h"

namespace CatEngine {

template <typename... Component> struct ComponentGroup {};

using AllComponents = ComponentGroup<
    TagComponent, LayerComponent, ObjectStateComponent, TransformComponent,
    CameraComponent, SpriteRendererComponent, CircleRendererComponent,
    MeshRendererComponent, DirectionalLightComponent, PointLightComponent, SpotLightComponent,
    BoxCollider2DComponent, CircleCollider2DComponent, Rigidbody2DComponent,
    Rigidbody3DComponent, BoxCollider3DComponent, SphereCollider3DComponent, CapsuleCollider3DComponent, MeshCollider3DComponent,
    ScriptComponentContainer, PrefabLinkComponent, RectTransformComponent,
    ButtonVisualComponent, PanelComponent, TextComponent, SliderComponent, DropdownComponent, InputTextComponent, CanvasComponent, CanvasGroupComponent, GridLayoutComponent,
    EventSystemComponent, SelectableComponent, AudioSourceComponent, AudioListenerComponent, AnimatorComponent, NetworkObjectComponent, AvatarComponent,
    XRRigComponent, XRGrabbableComponent, XRGrabAnchorComponent, XRLocomotionComponent, XRUIPointerComponent, XRHandModelComponent, XRAvatarComponent>;

template <typename T> const char *ComponentToString() { return "NULL"; }

// The registered names (Components.cpp): declared, so every file uses them, not the "NULL" above.
template <> const char *ComponentToString<TagComponent>();
template <> const char *ComponentToString<LayerComponent>();
template <> const char *ComponentToString<RelationshipComponent>();
template <> const char *ComponentToString<TransformComponent>();
template <> const char *ComponentToString<CameraComponent>();
template <> const char *ComponentToString<SpriteRendererComponent>();
template <> const char *ComponentToString<CircleRendererComponent>();
template <> const char *ComponentToString<MeshRendererComponent>();
template <> const char *ComponentToString<DirectionalLightComponent>();
template <> const char *ComponentToString<PointLightComponent>();
template <> const char *ComponentToString<SpotLightComponent>();
template <> const char *ComponentToString<BoxCollider2DComponent>();
template <> const char *ComponentToString<CircleCollider2DComponent>();
template <> const char *ComponentToString<Rigidbody2DComponent>();
template <> const char *ComponentToString<Rigidbody3DComponent>();
template <> const char *ComponentToString<BoxCollider3DComponent>();
template <> const char *ComponentToString<SphereCollider3DComponent>();
template <> const char *ComponentToString<CapsuleCollider3DComponent>();
template <> const char *ComponentToString<MeshCollider3DComponent>();
template <> const char *ComponentToString<ObjectStateComponent>();
template <> const char *ComponentToString<ScriptComponentContainer>();
template <> const char *ComponentToString<PrefabLinkComponent>();
template <> const char *ComponentToString<RectTransformComponent>();
template <> const char *ComponentToString<ButtonVisualComponent>();
template <> const char *ComponentToString<PanelComponent>();
template <> const char *ComponentToString<TextComponent>();
template <> const char *ComponentToString<SliderComponent>();
template <> const char *ComponentToString<DropdownComponent>();
template <> const char *ComponentToString<InputTextComponent>();
template <> const char *ComponentToString<CanvasComponent>();
template <> const char *ComponentToString<CanvasGroupComponent>();
template <> const char *ComponentToString<GridLayoutComponent>();
template <> const char *ComponentToString<EventSystemComponent>();
template <> const char *ComponentToString<SelectableComponent>();
template <> const char *ComponentToString<AudioSourceComponent>();
template <> const char *ComponentToString<AudioListenerComponent>();
template <> const char *ComponentToString<AnimatorComponent>();
template <> const char *ComponentToString<NetworkObjectComponent>();
template <> const char *ComponentToString<AvatarComponent>();
template <> const char *ComponentToString<XRRigComponent>();
template <> const char *ComponentToString<XRGrabbableComponent>();
template <> const char *ComponentToString<XRGrabAnchorComponent>();
template <> const char *ComponentToString<XRLocomotionComponent>();
template <> const char *ComponentToString<XRUIPointerComponent>();
template <> const char *ComponentToString<XRHandModelComponent>();
template <> const char *ComponentToString<XRAvatarComponent>();

template <> const char *ComponentToString<ScriptComponent>();

} // namespace CatEngine
