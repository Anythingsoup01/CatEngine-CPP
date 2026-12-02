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
  // Where the pointer (the mouse, or the ray) is on a UI element: `pixels` of the element's own
  // (canvas units) from its top-left corner, `normalized` the same as 0..1 of its size (outside
  // it: below 0 or above 1). False when there's no pointer, or the element isn't laid out.
  // Pairs with the pointer events (OnPointerDown, OnDrag...) to know where on it they happen.
  static bool GetPosition(uint64_t element, Vector2 &pixels, Vector2 &normalized) {
    return UIPointer_GetPosition && UIPointer_GetPosition(element, &pixels, &normalized);
  }
  // What a ray meets on the world-space UI right now, without pointing it (to find out whether a
  // fingertip is at a panel before pointing with it, say).
  static UIRayHit Raycast(Vector3 origin, Vector3 direction, float maxDistance) {
    UIRayHit hit;
    if (UIPointer_Raycast)
      hit.Hit = UIPointer_Raycast(&origin, &direction, maxDistance, &hit.Entity, &hit.Point, &hit.Distance);
    return hit;
  }
  // What the ray hit in the last UI update (for drawing the laser to it).
  static UIRayHit GetHit() {
    UIRayHit hit;
    hit.Hit = UIPointer_GetHit(&hit.Entity, &hit.Point, &hit.Distance);
    return hit;
  }
};

} // namespace CatEngine
