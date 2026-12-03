#pragma once

#include "Object.h"

#include "CircleRenderer.h"
#include "SpriteRenderer.h"
#include "MeshRenderer.h"

#include "Transform.h"

#include "Camera.h"

#include "Animator.h"
#include "Avatar.h"
#include "CatScriptCore/XR/XR.h"
#include "NetworkObject.h"
#include "AudioListener.h"
#include "AudioSource.h"
#include "BoxCollider2D.h"
#include "CircleCollider2D.h"
#include "Rigidbody2D.h"
#include "Rigidbody3D.h"
#include "BoxCollider3D.h"
#include "SphereCollider3D.h"
#include "CapsuleCollider3D.h"
#include "MeshCollider3D.h"

#include "Tag.h"
#include "Layer.h"

#include "Relationship.h"

#include "Script.h"

#include "UIComponents.h"

namespace CatEngine {

#define ENGINE_COMPONENT_LIST(X) \
    X(Tag)                       \
    X(Layer)                     \
    X(Relationship)              \
    X(Transform)                 \
    X(Camera)                    \
    X(SpriteRenderer)            \
    X(CircleRenderer)            \
    X(MeshRenderer)              \
    X(BoxCollider2D)             \
    X(CircleCollider2D)          \
    X(Rigidbody2D)               \
    X(Rigidbody3D)               \
    X(BoxCollider3D)             \
    X(SphereCollider3D)          \
    X(CapsuleCollider3D)         \
    X(MeshCollider3D)            \
    X(Script)                    \
    X(RectTransform)             \
    X(Canvas)                    \
    X(CanvasGroup)               \
    X(Panel)                     \
    X(Text)                      \
    X(Slider)                    \
    X(Dropdown)                  \
    X(InputText)                 \
    X(Button)                    \
    X(Selectable)                \
    X(AudioSource)               \
    X(AudioListener)             \
    X(Animator)                  \
    X(Avatar)                    \
    X(NetworkObject)             \
    X(XRRig)                    \
    X(XRGrabbable)              \
    X(XRLocomotion)             \
    X(XRUIPointer)              \
    X(XRHandModel)              \
    X(XRAvatar)                 \
    X(EventSystem)


// Object's HasComponent / GetComponent for each (a component it doesn't have reads as empty).
#define X(Type)                                                                                                          \
  template <> inline bool Object::HasComponent<Type>() { return Object_HasComponent(m_EntityID, #Type); }               \
  template <> inline Type Object::GetComponent<Type>() { return HasComponent<Type>() ? Type{m_EntityID} : Type{0}; }
ENGINE_COMPONENT_LIST(X)
#undef X

} // namespace CatEngine
