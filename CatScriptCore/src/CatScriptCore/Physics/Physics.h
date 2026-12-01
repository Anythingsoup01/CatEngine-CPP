#pragma once

// CatPhysics' interface: a script implements CatPhysics::Backend (and World) to be an engine.
#include <CatPhysics/PhysicsAPI.h>

#include "CatScriptCore/InternalCalls/InternalCalls.h"
#include "CatScriptCore/Types/Vector.h"

#include <cstdint>
#include <string>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// Physics: which engine runs the game's physics, changeable while it runs, and your own.
//
//   Physics::SetEngine(Physics::Dimension::Three, "PhysX"); // now: the bodies carry on
//
// An in-house engine is a class implementing CatPhysics::Backend (CreateWorld) and
// CatPhysics::World (bodies, stepping, contacts, rays): see CatPhysics/include/CatPhysics/
// PhysicsAPI.h, and the Box2D / Jolt / Bullet / PhysX backends for complete examples.
//
//   static MyEngine s_Engine;                                 // it must outlive its use
//   Physics::RegisterEngine("MyEngine", &s_Engine);           // (in OnCreate, say)
//   Physics::SetEngine(Physics::Dimension::Three, "MyEngine");
//
// Registered, it's also a choice in Project Settings > Physics. When scripts reload it goes,
// and the game moves back to the project's engine first.
// ---------------------------------------------------------------------------------------------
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
};

} // namespace CatEngine
