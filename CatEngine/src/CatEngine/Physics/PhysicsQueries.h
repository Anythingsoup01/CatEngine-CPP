#pragma once

#include "CatEngine/Core/UUID.h"

#include <glm/glm.hpp>

#include <vector>

namespace CatEngine {

class Scene;

// Shape queries against a scene's 3D colliders (Box, Sphere, Capsule and Mesh Collider 3D: its
// triangles), worked out from the colliders themselves, so they answer the same whichever physics
// engine runs (and on a server). Inactive objects and colliders are left out, triggers unless
// asked for, and objects on interaction layers outside the mask.
namespace PhysicsQueries {

struct Hit {
  UUID Entity = 0;
  glm::vec3 Point{0.0f};  // on the collider, nearest the query (a cast: where it touched)
  glm::vec3 Normal{0.0f}; // from the collider out toward the query
  float Distance = 0.0f;  // an overlap: how far inside (0 at the surface); a cast: along it, 0..1
};

struct Options {
  UUID Ignore = 0;       // this object and everything under it (the caster's own body)
  std::vector<UUID> IgnoreAlso; // more to leave out the same way
  bool Triggers = false; // include trigger colliders
  bool Dynamic = true;   // include colliders on dynamic bodies (their Rigidbody 3D's, or a parent's)
  uint32_t LayerMask = 0xFFFFFFFFu; // interaction layers (bit = the layer's slot in Settings > Layers)
};

// Everything within a capsule: the segment a..b swept by `radius` (a == b: a sphere). Nearest
// first.
std::vector<Hit> Overlap(Scene &scene, const glm::vec3 &a, const glm::vec3 &b, float radius, const Options &options);
// The first thing a sphere of `radius` moving from `from` to `to` touches.
bool SphereCast(Scene &scene, const glm::vec3 &from, const glm::vec3 &to, float radius, const Options &options, Hit &out);

} // namespace PhysicsQueries
} // namespace CatEngine
