#pragma once

#include "CatScriptCore/InternalCalls/InternalCalls.h"
#include "CatScriptCore/Types/Vector.h"

#include <cstdint>

namespace CatEngine {

struct UIRayHit {
  bool Hit = false;
  uint64_t Entity = 0;    // the UI element under the ray
  Vector3 Point{0.0f, 0.0f, 0.0f};
  float Distance = 0.0f;  // from the ray's origin
};

// Pointing at world-space UI with a ray instead of the mouse: a VR controller's laser, a crosshair.
// Set it every frame it points (it lasts one update); `pressed` is its button. Hover, clicks,
// dragging sliders and scrollbars all work as with the mouse. Needs an Event System in the scene.
struct UIPointer {
  static void SetRay(Vector3 origin, Vector3 direction, bool pressed, float maxDistance = 20.0f) {
    UIPointer_SetRay(&origin, &direction, pressed, maxDistance);
  }
  // What the ray hit in the last UI update (for drawing the laser to it).
  static UIRayHit GetHit() {
    UIRayHit hit;
    hit.Hit = UIPointer_GetHit(&hit.Entity, &hit.Point, &hit.Distance);
    return hit;
  }
};

} // namespace CatEngine
