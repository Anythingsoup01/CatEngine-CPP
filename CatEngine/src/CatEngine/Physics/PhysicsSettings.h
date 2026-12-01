#pragma once

#include <glm/glm.hpp>
#include <string>

namespace CatEngine {

// A project's physics (Project Settings > Physics): which engine runs 2D and which 3D, and how.
struct PhysicsSettings {
  std::string Backend2D = "Box2D"; // a CatPhysics backend (or one a script registered)
  std::string Backend3D = "Jolt";
  glm::vec2 Gravity2D{0.0f, -9.81f};
  glm::vec3 Gravity3D{0.0f, -9.81f, 0.0f};
  float FixedTimeStep = 1.0f / 50.0f; // seconds per physics step (and OnFixedUpdate)
  int SubSteps2D = 4;
  int SubSteps3D = 1;
};

} // namespace CatEngine
