#pragma once

// CatPhysics' interface: a script implements CatPhysics::Backend (and World) to be an engine.
#include <CatPhysics/PhysicsAPI.h>

#include "CatScriptCore/InternalCalls/InternalCalls.h"
#include "CatScriptCore/Types/Vector.h"

#include <cstdint>
#include <algorithm>
#include <initializer_list>
#include <string>
#include <vector>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// Physics: which engine runs the game's physics, changeable while it runs, and your own.
//
//   Physics::SetEngine(Physics::Dimension::Three, "Bullet"); // now: the bodies carry on
//
// An in-house engine is a class implementing CatPhysics::Backend (CreateWorld) and
// CatPhysics::World (bodies, stepping, contacts, rays): see CatPhysics/include/CatPhysics/
// PhysicsAPI.h, and the Box2D / Jolt / Bullet backends for complete examples.
//
//   static MyEngine s_Engine;                                 // it must outlive its use
//   Physics::RegisterEngine("MyEngine", &s_Engine);           // (in OnCreate, say)
//   Physics::SetEngine(Physics::Dimension::Three, "MyEngine");
//
// Registered, it's also a choice in Project Settings > Physics. When scripts reload it goes,
// and the game moves back to the project's engine first.
// ---------------------------------------------------------------------------------------------
// What a shape query found (Physics::ShapeHit), and what it looks at (Physics::QueryOptions).
struct PhysicsShapeHit {
  uint64_t Entity = 0;
  Vector3 Point;         // on the collider, nearest the query (a cast: where it touched)
  Vector3 Normal;        // from the collider out toward the query
  float Distance = 0.0f; // an overlap: how far inside; a cast: how far along, 0..1
};
struct PhysicsQueryOptions {
  uint64_t Ignore = 0;           // this object and everything under it (the caster's own body)
  bool Triggers = false;         // include trigger colliders
  uint32_t Layers = 0xFFFFFFFFu; // interaction layers to look at (LayerMask)
};

class Physics {
public:
  enum class Dimension : int32_t { Two = 2, Three = 3 };
  struct RayHit {
    uint64_t Entity = 0; // the object hit
    Vector3 Point, Normal;
  };

  static bool RegisterEngine(const std::string &name, CatPhysics::Backend *backend) {
    return Physics_RegisterEngine(name.c_str(), backend);
  }
  static void UnregisterEngine(const std::string &name) { Physics_UnregisterEngine(name.c_str()); }

  // Another engine for 2D or 3D, now if the game is running (else what it starts with).
  static bool SetEngine(Dimension dimension, const std::string &name) { return Physics_SetEngine((int32_t)dimension, name.c_str()); }
  static std::string GetEngine(Dimension dimension) {
    const char *name = Physics_GetEngine((int32_t)dimension);
    return name ? name : "";
  }

  static void SetGravity(Dimension dimension, Vector3 gravity) { Physics_SetGravity((int32_t)dimension, &gravity); }
  static Vector3 GetGravity(Dimension dimension) {
    Vector3 gravity;
    Physics_GetGravity((int32_t)dimension, &gravity);
    return gravity;
  }

  // The nearest body between two points (sensors ignored).
  static bool RayCast(Dimension dimension, Vector3 from, Vector3 to, RayHit &hit) {
    return Physics_RayCast((int32_t)dimension, &from, &to, &hit.Entity, &hit.Point, &hit.Normal);
  }

  // ---- Shape queries (3D, API 19) ----
  // Worked out from the 3D colliders themselves (the same on every physics engine, and on a
  // server); mesh colliders by their triangles. Inactive objects are left out, and objects on
  // interaction layers outside the options' mask.
  // (declared outside the class: a default argument can't use a nested struct's initializers)
  using ShapeHit = PhysicsShapeHit;
  using QueryOptions = PhysicsQueryOptions;
  // The mask of interaction layers by name (Settings > Layers): LayerMask({"Creatures", "Default"}).
  static uint32_t LayerMask(std::initializer_list<const char *> names) {
    uint32_t mask = 0;
    for (const char *name : names)
      if (const int32_t i = Physics_LayerIndex ? Physics_LayerIndex(name) : -1; i >= 0 && i < 32)
        mask |= 1u << i;
    return mask;
  }
  // What's within `radius` of the segment a..b (a capsule), deepest first.
  static std::vector<ShapeHit> OverlapCapsule(Vector3 a, Vector3 b, float radius, QueryOptions options = {}) {
    std::vector<ShapeHit> hits;
    if (!Physics_Overlap)
      return hits;
    hits.resize(16);
    int32_t n = Physics_Overlap(&a, &b, radius, options.Ignore, options.Triggers, options.Layers, hits.data(), (int32_t)hits.size());
    if (n > (int32_t)hits.size()) {
      hits.resize(n);
      n = Physics_Overlap(&a, &b, radius, options.Ignore, options.Triggers, options.Layers, hits.data(), (int32_t)hits.size());
    }
    hits.resize(std::max(0, std::min(n, (int32_t)hits.size())));
    return hits;
  }
  static std::vector<ShapeHit> OverlapSphere(Vector3 center, float radius, QueryOptions options = {}) {
    return OverlapCapsule(center, center, radius, options);
  }
  // The first thing a sphere moving from `from` to `to` touches.
  static bool SphereCast(Vector3 from, Vector3 to, float radius, ShapeHit &hit, QueryOptions options = {}) {
    return Physics_SphereCast && Physics_SphereCast(&from, &to, radius, options.Ignore, options.Triggers, options.Layers, &hit);
  }
};

} // namespace CatEngine
