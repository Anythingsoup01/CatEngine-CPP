#pragma once

#include "CatEngine/AssetManager/Asset.h"

#include <glm/glm.hpp>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// 3D physics: a Rigidbody3D and colliders on the same entity (each collider adds a shape to its
// body). Run by the project's 3D engine (Project Settings > Physics: Jolt, PhysX, Bullet...).
// Sizes are scaled by the entity's world scale.
// ---------------------------------------------------------------------------------------------
struct Rigidbody3DComponent {
  bool Active = true;
  enum class BodyType { Static = 0, Kinematic, Dynamic };
  BodyType Type = BodyType::Dynamic;
  float LinearDamping = 0.0f;
  float AngularDamping = 0.05f;
  float GravityScale = 1.0f;
  bool FixedRotation = false; // doesn't turn
  bool Continuous = false;    // fast-moving: checked between steps so it doesn't tunnel

  bool RuntimeDirty = false;
  bool EditDirty = false;
  bool PrefabDirty = false;
  uint64_t RuntimeBody = 0; // (the physics engine's body, while playing)
};

// What every 3D collider has.
struct Collider3DMaterial {
  bool Active = true;
  bool IsTrigger = false; // reports overlaps, doesn't collide
  glm::vec3 Offset{0.0f};
  float Density = 1.0f;   // mass = density x volume
  float Friction = 0.5f;
  float Restitution = 0.0f; // bounciness

  bool RuntimeDirty = false; // (changed while playing: the body is rebuilt)
  bool EditDirty = false;
  bool PrefabDirty = false;
};

struct BoxCollider3DComponent : Collider3DMaterial {
  glm::vec3 Size{0.5f};     // half extents (as BoxCollider2D's Size)
  glm::vec3 Rotation{0.0f}; // degrees
};

struct SphereCollider3DComponent : Collider3DMaterial {
  float Radius = 0.5f;
};

struct CapsuleCollider3DComponent : Collider3DMaterial {
  float Radius = 0.5f;
  float HalfHeight = 0.5f; // between the caps' centres, along the entity's up (y)
};

// A mesh's shape: its convex hull (any body), or its triangles (static bodies only).
struct MeshCollider3DComponent : Collider3DMaterial {
  AssetHandle Mesh = 0; // 0: the entity's Mesh Renderer's mesh
  bool Convex = true;
};

} // namespace CatEngine
