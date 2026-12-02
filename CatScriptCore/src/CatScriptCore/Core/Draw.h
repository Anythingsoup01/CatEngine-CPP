#pragma once

#include "CatScriptCore/InternalCalls/InternalCalls.h"
#include "CatScriptCore/Types/Vector.h"

#include <cmath>

namespace CatEngine {

// Lines in the world, for this frame only (call it every frame it should show): drawn in the game
// view and in every RenderTexture view (a headset's eyes). Pointers, arcs, debug shapes.
// Colours are r g b a, 0..1.
struct Draw {
  static void Line(Vector3 a, Vector3 b, Vector4 color = {1.0f, 1.0f, 1.0f, 1.0f}) { Draw_Line(&a, &b, &color); }

  static void Ray(Vector3 origin, Vector3 direction, float length, Vector4 color = {1.0f, 1.0f, 1.0f, 1.0f}) {
    Line(origin, {origin.X + direction.X * length, origin.Y + direction.Y * length, origin.Z + direction.Z * length}, color);
  }

  // A small three-axis cross.
  static void Point(Vector3 p, float size = 0.02f, Vector4 color = {1.0f, 1.0f, 1.0f, 1.0f}) {
    const float h = size * 0.5f;
    Line({p.X - h, p.Y, p.Z}, {p.X + h, p.Y, p.Z}, color);
    Line({p.X, p.Y - h, p.Z}, {p.X, p.Y + h, p.Z}, color);
    Line({p.X, p.Y, p.Z - h}, {p.X, p.Y, p.Z + h}, color);
  }

  // A circle around `normal` (a unit vector).
  static void Circle(Vector3 center, Vector3 normal, float radius, Vector4 color = {1.0f, 1.0f, 1.0f, 1.0f}, int segments = 24) {
    // Two directions across the normal.
    Vector3 a = std::fabs(normal.Y) < 0.9f ? Vector3(0.0f, 1.0f, 0.0f) : Vector3(1.0f, 0.0f, 0.0f);
    Vector3 u = Cross(normal, a), v;
    const float ul = std::sqrt(u.X * u.X + u.Y * u.Y + u.Z * u.Z);
    u = {u.X / ul, u.Y / ul, u.Z / ul};
    v = Cross(normal, u);
    Vector3 previous{};
    for (int i = 0; i <= segments; ++i) {
      const float t = (float)i / (float)segments * 6.2831853f;
      const float c = std::cos(t) * radius, s = std::sin(t) * radius;
      const Vector3 p{center.X + u.X * c + v.X * s, center.Y + u.Y * c + v.Y * s, center.Z + u.Z * c + v.Z * s};
      if (i > 0)
        Line(previous, p, color);
      previous = p;
    }
  }

  static void WireSphere(Vector3 center, float radius, Vector4 color = {1.0f, 1.0f, 1.0f, 1.0f}, int segments = 16) {
    Circle(center, {1.0f, 0.0f, 0.0f}, radius, color, segments);
    Circle(center, {0.0f, 1.0f, 0.0f}, radius, color, segments);
    Circle(center, {0.0f, 0.0f, 1.0f}, radius, color, segments);
  }

private:
  static Vector3 Cross(Vector3 a, Vector3 b) { return {a.Y * b.Z - a.Z * b.Y, a.Z * b.X - a.X * b.Z, a.X * b.Y - a.Y * b.X}; }
};

} // namespace CatEngine
