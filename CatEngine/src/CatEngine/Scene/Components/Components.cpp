#include "cepch.h"
#include "Components.h"



namespace CatEngine
{
#define REGISTER_COMPONENT_TYPE(TYPE) \
    template<> const char* ComponentToString<TYPE>() { return #TYPE; }

    REGISTER_COMPONENT_TYPE(TagComponent);
    REGISTER_COMPONENT_TYPE(LayerComponent);
    REGISTER_COMPONENT_TYPE(RelationshipComponent);
    REGISTER_COMPONENT_TYPE(TransformComponent);
    REGISTER_COMPONENT_TYPE(CameraComponent);
    REGISTER_COMPONENT_TYPE(SpriteRendererComponent);
    REGISTER_COMPONENT_TYPE(CircleRendererComponent);
    REGISTER_COMPONENT_TYPE(MeshRendererComponent);
    REGISTER_COMPONENT_TYPE(DirectionalLightComponent);
    REGISTER_COMPONENT_TYPE(PointLightComponent);
    REGISTER_COMPONENT_TYPE(SpotLightComponent);
    REGISTER_COMPONENT_TYPE(BoxCollider2DComponent);
    REGISTER_COMPONENT_TYPE(CircleCollider2DComponent);
    REGISTER_COMPONENT_TYPE(Rigidbody2DComponent);
    REGISTER_COMPONENT_TYPE(Rigidbody3DComponent);
    REGISTER_COMPONENT_TYPE(BoxCollider3DComponent);
    REGISTER_COMPONENT_TYPE(SphereCollider3DComponent);
    REGISTER_COMPONENT_TYPE(CapsuleCollider3DComponent);
    REGISTER_COMPONENT_TYPE(MeshCollider3DComponent);
    REGISTER_COMPONENT_TYPE(ScriptComponent);
    REGISTER_COMPONENT_TYPE(ObjectStateComponent);
    REGISTER_COMPONENT_TYPE(ScriptComponentContainer);
    REGISTER_COMPONENT_TYPE(PrefabLinkComponent);
    REGISTER_COMPONENT_TYPE(RectTransformComponent);
    REGISTER_COMPONENT_TYPE(ButtonVisualComponent);
    REGISTER_COMPONENT_TYPE(PanelComponent);
    REGISTER_COMPONENT_TYPE(TextComponent);
    REGISTER_COMPONENT_TYPE(SliderComponent);
    REGISTER_COMPONENT_TYPE(DropdownComponent);
    REGISTER_COMPONENT_TYPE(InputTextComponent);
    REGISTER_COMPONENT_TYPE(CanvasComponent);
    REGISTER_COMPONENT_TYPE(CanvasGroupComponent);
    REGISTER_COMPONENT_TYPE(GridLayoutComponent);
    REGISTER_COMPONENT_TYPE(EventSystemComponent);
    REGISTER_COMPONENT_TYPE(SelectableComponent);
    REGISTER_COMPONENT_TYPE(AudioSourceComponent);
    REGISTER_COMPONENT_TYPE(AudioListenerComponent);
    REGISTER_COMPONENT_TYPE(AnimatorComponent);
    REGISTER_COMPONENT_TYPE(NetworkObjectComponent);
    REGISTER_COMPONENT_TYPE(AvatarComponent);
    REGISTER_COMPONENT_TYPE(XRRigComponent);
    REGISTER_COMPONENT_TYPE(XRGrabbableComponent);
    REGISTER_COMPONENT_TYPE(XRGrabAnchorComponent);
    REGISTER_COMPONENT_TYPE(XRLocomotionComponent);
    REGISTER_COMPONENT_TYPE(XRUIPointerComponent);
    REGISTER_COMPONENT_TYPE(XRHandModelComponent);
    REGISTER_COMPONENT_TYPE(XRAvatarComponent);


}
