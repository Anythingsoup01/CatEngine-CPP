#include "cepch.h" // IWYU pragma: keep

#include "PhysicsQueries.h"

#include "CatEngine/Math/Math.h"
#include "CatEngine/Project/Project.h"
#include "CatEngine/Renderer/Mesh.h"
#include "CatEngine/Scene/Components/Components.h"
#include "CatEngine/Scene/Entity.h"
#include "CatEngine/Scene/Scene.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cfloat>
#include <unordered_map>
#include <unordered_set>

#include <glm/gtc/matrix_transform.hpp>

namespace CatEngine::PhysicsQueries {

namespace {

struct MeshCache;

// A collider in the world: a box (oriented), or a capsule (a sphere when its half height is 0).
struct WorldShape {
  UUID Entity = 0;
  bool Box = false;
  glm::vec3 Center{0.0f};
  glm::quat Rotation{1.0f, 0.0f, 0.0f, 0.0f};
  glm::vec3 HalfExtents{0.0f}; // a box
  float Radius = 0.0f;         // a capsule or sphere
  float HalfHeight = 0.0f;     // a capsule: along its rotation's y
  const MeshCache *Mesh = nullptr;                    // a mesh: its triangles in the world
  glm::vec3 BoundsMin{0.0f}, BoundsMax{0.0f};          // a mesh's, in the world
};

// A mesh collider's triangles in the world, kept while its object doesn't move.
// Its triangles are filed in a grid over X and Z, so a query only looks at those near it.
struct MeshCache {
  glm::mat4 World{0.0f};
  AssetHandle Mesh = 0;
  std::vector<glm::vec3> Triangles; // three corners a triangle
  glm::vec3 Min{0.0f}, Max{0.0f};
  int CellsX = 1, CellsZ = 1;
  float CellSize = 1.0f;
  std::vector<uint32_t> CellStart;  // cell -> its first entry in CellTriangles (CellsX * CellsZ + 1)
  std::vector<uint32_t> CellTriangles;
  mutable std::vector<uint32_t> Seen; // triangle -> the query that last looked at it
  mutable uint32_t Query = 0;

  void BuildGrid() {
    const size_t count = Triangles.size() / 3;
    const glm::vec2 extent(std::max(Max.x - Min.x, 1e-3f), std::max(Max.z - Min.z, 1e-3f));
    // About two triangles a cell, no more than 256 cells a side.
    CellSize = std::max(std::sqrt(extent.x * extent.y / std::max<size_t>(count / 2, 1)), 1e-3f);
    CellsX = std::clamp((int)std::ceil(extent.x / CellSize), 1, 256);
    CellsZ = std::clamp((int)std::ceil(extent.y / CellSize), 1, 256);
    CellSize = std::max(extent.x / CellsX, extent.y / CellsZ);
    std::vector<uint32_t> counts((size_t)CellsX * CellsZ, 0);
    auto cells = [&](size_t t, auto &&each) {
      const glm::vec3 &a = Triangles[t * 3], &b = Triangles[t * 3 + 1], &c = Triangles[t * 3 + 2];
      int x0, z0, x1, z1;
      Range(glm::min(glm::min(a, b), c), glm::max(glm::max(a, b), c), x0, z0, x1, z1);
      for (int z = z0; z <= z1; ++z)
        for (int x = x0; x <= x1; ++x)
          each((size_t)z * CellsX + x);
    };
    for (size_t t = 0; t < count; ++t)
      cells(t, [&](size_t cell) { counts[cell]++; });
    CellStart.assign(counts.size() + 1, 0);
    for (size_t i = 0; i < counts.size(); ++i)
      CellStart[i + 1] = CellStart[i] + counts[i];
    CellTriangles.assign(CellStart.back(), 0);
    std::vector<uint32_t> fill(CellStart.begin(), CellStart.end() - 1);
    for (size_t t = 0; t < count; ++t)
      cells(t, [&](size_t cell) { CellTriangles[fill[cell]++] = (uint32_t)t; });
    Seen.assign(count, 0);
    Query = 0;
  }
  // The cells a box covers (clamped to the grid).
  void Range(const glm::vec3 &lo, const glm::vec3 &hi, int &x0, int &z0, int &x1, int &z1) const {
    x0 = std::clamp((int)std::floor((lo.x - Min.x) / CellSize), 0, CellsX - 1);
    z0 = std::clamp((int)std::floor((lo.z - Min.z) / CellSize), 0, CellsZ - 1);
    x1 = std::clamp((int)std::floor((hi.x - Min.x) / CellSize), 0, CellsX - 1);
    z1 = std::clamp((int)std::floor((hi.z - Min.z) / CellSize), 0, CellsZ - 1);
  }
  // Each triangle whose bounds meet lo..hi, once: f(pointer to its three corners).
  template <typename F> void ForTriangles(const glm::vec3 &lo, const glm::vec3 &hi, F &&f) const {
    if (glm::any(glm::greaterThan(Min, hi)) || glm::any(glm::lessThan(Max, lo)))
      return;
    if (++Query == 0) { // (wrapped: start the marks again)
      std::fill(Seen.begin(), Seen.end(), 0);
      Query = 1;
    }
    int x0, z0, x1, z1;
    Range(lo, hi, x0, z0, x1, z1);
    for (int z = z0; z <= z1; ++z)
      for (int x = x0; x <= x1; ++x) {
        const size_t cell = (size_t)z * CellsX + x;
        for (uint32_t k = CellStart[cell]; k < CellStart[cell + 1]; ++k) {
          const uint32_t t = CellTriangles[k];
          if (Seen[t] == Query)
            continue;
          Seen[t] = Query;
          const glm::vec3 *tri = &Triangles[(size_t)t * 3];
          const glm::vec3 tlo = glm::min(glm::min(tri[0], tri[1]), tri[2]);
          const glm::vec3 thi = glm::max(glm::max(tri[0], tri[1]), tri[2]);
          if (glm::any(glm::greaterThan(tlo, hi)) || glm::any(glm::lessThan(thi, lo)))
            continue;
          f(tri);
        }
      }
  }
};
std::unordered_map<uint64_t, MeshCache> s_MeshCache;

// The point of triangle abc nearest p (Ericson, Real-Time Collision Detection 5.1.5).
glm::vec3 ClosestOnTriangle(const glm::vec3 &p, const glm::vec3 &a, const glm::vec3 &b, const glm::vec3 &c) {
  const glm::vec3 ab = b - a, ac = c - a, ap = p - a;
  const float d1 = glm::dot(ab, ap), d2 = glm::dot(ac, ap);
  if (d1 <= 0.0f && d2 <= 0.0f)
    return a;
  const glm::vec3 bp = p - b;
  const float d3 = glm::dot(ab, bp), d4 = glm::dot(ac, bp);
  if (d3 >= 0.0f && d4 <= d3)
    return b;
  const float vc = d1 * d4 - d3 * d2;
  if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f)
    return a + ab * (d1 / (d1 - d3));
  const glm::vec3 cp = p - c;
  const float d5 = glm::dot(ab, cp), d6 = glm::dot(ac, cp);
  if (d6 >= 0.0f && d5 <= d6)
    return c;
  const float vb = d5 * d2 - d1 * d6;
  if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f)
    return a + ac * (d2 / (d2 - d6));
  const float va = d3 * d6 - d5 * d4;
  if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f)
    return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
  const float denom = 1.0f / (va + vb + vc);
  return a + ab * (vb * denom) + ac * (vc * denom);
}

glm::vec3 ClosestOnSegment(const glm::vec3 &a, const glm::vec3 &b, const glm::vec3 &p) {
  const glm::vec3 ab = b - a;
  const float len2 = glm::dot(ab, ab);
  if (len2 < 1e-12f)
    return a;
  return a + ab * std::clamp(glm::dot(p - a, ab) / len2, 0.0f, 1.0f);
}

// The closest points between segments p1..q1 and p2..q2 (Ericson, Real-Time Collision Detection).
void ClosestSegmentSegment(const glm::vec3 &p1, const glm::vec3 &q1, const glm::vec3 &p2, const glm::vec3 &q2, glm::vec3 &c1,
                           glm::vec3 &c2) {
  const glm::vec3 d1 = q1 - p1, d2 = q2 - p2, r = p1 - p2;
  const float a = glm::dot(d1, d1), e = glm::dot(d2, d2), f = glm::dot(d2, r);
  float s = 0.0f, t = 0.0f;
  if (a <= 1e-12f && e <= 1e-12f) {
    c1 = p1;
    c2 = p2;
    return;
  }
  if (a <= 1e-12f) {
    t = std::clamp(f / e, 0.0f, 1.0f);
  } else {
    const float c = glm::dot(d1, r);
    if (e <= 1e-12f) {
      s = std::clamp(-c / a, 0.0f, 1.0f);
    } else {
      const float b = glm::dot(d1, d2), denom = a * e - b * b;
      s = denom > 1e-12f ? std::clamp((b * f - c * e) / denom, 0.0f, 1.0f) : 0.0f;
      t = (b * s + f) / e;
      if (t < 0.0f) {
        t = 0.0f;
        s = std::clamp(-c / a, 0.0f, 1.0f);
      } else if (t > 1.0f) {
        t = 1.0f;
        s = std::clamp((b - c) / a, 0.0f, 1.0f);
      }
    }
  }
  c1 = p1 + d1 * s;
  c2 = p2 + d2 * t;
}

// The point of a shape (its solid, radius included) nearest p, and how far p is from it
// (0 inside).
float PointDistance(const WorldShape &s, const glm::vec3 &p, glm::vec3 &nearest) {
  if (s.Mesh) {
    // Looked for in a growing box around p, until the nearest found is inside it.
    float best = FLT_MAX;
    const glm::vec3 far = glm::max(glm::abs(p - s.Mesh->Min), glm::abs(p - s.Mesh->Max));
    const float whole = std::max({far.x, far.y, far.z});
    for (float reach = s.Mesh->CellSize; best == FLT_MAX || best > reach; reach *= 2.0f) {
      s.Mesh->ForTriangles(p - reach, p + reach, [&](const glm::vec3 *t) {
        const glm::vec3 q = ClosestOnTriangle(p, t[0], t[1], t[2]);
        const float d = glm::length(p - q);
        if (d < best) {
          best = d;
          nearest = q;
        }
      });
      if (reach >= whole)
        break;
    }
    return best;
  }
  if (s.Box) {
    const glm::quat inv = glm::inverse(s.Rotation);
    const glm::vec3 local = inv * (p - s.Center);
    const glm::vec3 clamped = glm::clamp(local, -s.HalfExtents, s.HalfExtents);
    nearest = s.Center + s.Rotation * clamped;
    return glm::length(local - clamped);
  }
  const glm::vec3 axis = s.Rotation * glm::vec3(0.0f, s.HalfHeight, 0.0f);
  const glm::vec3 core = ClosestOnSegment(s.Center - axis, s.Center + axis, p);
  const glm::vec3 d = p - core;
  const float len = glm::length(d);
  if (len <= s.Radius) {
    nearest = p;
    return 0.0f;
  }
  nearest = core + d * (s.Radius / len);
  return len - s.Radius;
}

// How far the segment a..b comes to a shape, where along it (0..1) and the nearest point on the
// shape. Distance from a point moving along a line to a convex solid is convex in t, so a
// ternary search finds its least; capsules are solved exactly.
float TriangleSegmentDistance(const glm::vec3 &a, const glm::vec3 &b, const glm::vec3 *tri, float &t, glm::vec3 &nearest) {
  auto at = [&](float u, glm::vec3 &q) {
    const glm::vec3 p = glm::mix(a, b, u);
    q = ClosestOnTriangle(p, tri[0], tri[1], tri[2]);
    return glm::length(p - q);
  };
  float lo = 0.0f, hi = 1.0f;
  glm::vec3 q;
  for (int i = 0; i < 40 && hi - lo > 1e-5f; ++i) {
    const float m1 = lo + (hi - lo) / 3.0f, m2 = hi - (hi - lo) / 3.0f;
    if (at(m1, q) <= at(m2, q))
      hi = m2;
    else
      lo = m1;
  }
  t = 0.5f * (lo + hi);
  return at(t, nearest);
}

float SegmentDistance(const WorldShape &s, const glm::vec3 &a, const glm::vec3 &b, float &t, glm::vec3 &nearest, float within = FLT_MAX) {
  if (s.Mesh) {
    // Each triangle is convex on its own; only those near the segment are worked out exactly.
    float best = FLT_MAX;
    const float reach = within == FLT_MAX ? 1e30f : within;
    s.Mesh->ForTriangles(glm::min(a, b) - reach, glm::max(a, b) + reach, [&](const glm::vec3 *tri) {
      float u;
      glm::vec3 q;
      const float d = TriangleSegmentDistance(a, b, tri, u, q);
      if (d < best) {
        best = d;
        t = u;
        nearest = q;
      }
    });
    return best;
  }
  if (!s.Box) {
    const glm::vec3 axis = s.Rotation * glm::vec3(0.0f, s.HalfHeight, 0.0f);
    glm::vec3 onSeg, onCore;
    ClosestSegmentSegment(a, b, s.Center - axis, s.Center + axis, onSeg, onCore);
    const glm::vec3 ab = b - a;
    const float len2 = glm::dot(ab, ab);
    t = len2 > 1e-12f ? std::clamp(glm::dot(onSeg - a, ab) / len2, 0.0f, 1.0f) : 0.0f;
    return PointDistance(s, onSeg, nearest);
  }
  float lo = 0.0f, hi = 1.0f;
  glm::vec3 n;
  for (int i = 0; i < 48 && hi - lo > 1e-5f; ++i) {
    const float m1 = lo + (hi - lo) / 3.0f, m2 = hi - (hi - lo) / 3.0f;
    if (PointDistance(s, glm::mix(a, b, m1), n) <= PointDistance(s, glm::mix(a, b, m2), n))
      hi = m2;
    else
      lo = m1;
  }
  t = 0.5f * (lo + hi);
  return PointDistance(s, glm::mix(a, b, t), nearest);
}

glm::vec3 ScaleOf(Entity e) {
  glm::vec3 position, euler, scale;
  Math::DecomposeTransform(e.GetWorldTransform(), position, euler, scale);
  return scale;
}

// On a dynamic body: its own Rigidbody 3D's, or the nearest parent's that has one.
bool OnDynamicBody(Scene &scene, Entity e) {
  for (int depth = 0; e && depth < 256; ++depth) {
    if (e.HasComponent<Rigidbody3DComponent>())
      return e.GetComponent<Rigidbody3DComponent>().Type == Rigidbody3DComponent::BodyType::Dynamic;
    const UUID parent = e.GetComponent<RelationshipComponent>().Parent;
    if (parent == 0)
      return false;
    e = scene.GetEntityByUUID(parent);
  }
  return false;
}

bool Under(Scene &scene, Entity e, UUID root) {
  for (int depth = 0; e && depth < 256; ++depth) {
    if (e.GetUUID() == root)
      return true;
    const UUID parent = e.GetComponent<RelationshipComponent>().Parent;
    if (parent == 0)
      return false;
    e = scene.GetEntityByUUID(parent);
  }
  return false;
}

std::vector<WorldShape> Collect(Scene &scene, const Options &options) {
  std::vector<WorldShape> shapes;
  auto add = [&](Entity e, const Collider3DMaterial &c, auto &&fill) {
    if (!c.Active || (c.IsTrigger && !options.Triggers))
      return;
    if (!e.GetComponent<ObjectStateComponent>().Active)
      return;
    if (options.Ignore != 0 && Under(scene, e, options.Ignore))
      return;
    for (UUID other : options.IgnoreAlso)
      if (other != 0 && Under(scene, e, other))
        return;
    if (!options.Dynamic && OnDynamicBody(scene, e))
      return;
    if (options.LayerMask != 0xFFFFFFFFu) {
      int layer = 0;
      if (e.HasComponent<LayerComponent>())
        layer = std::max(Project::GetConfig().Layers.InteractionIndex(e.GetComponent<LayerComponent>().Layer), 0);
      if (!(options.LayerMask & (1u << layer)))
        return;
    }
    glm::vec3 position, euler, scale;
    Math::DecomposeTransform(e.GetWorldTransform(), position, euler, scale);
    WorldShape s;
    s.Entity = e.GetUUID();
    s.Rotation = glm::quat(euler);
    s.Center = position + s.Rotation * (c.Offset * scale);
    fill(s, glm::abs(scale));
    shapes.push_back(s);
  };
  auto &registry = scene.GetReg();
  for (auto id : registry.view<BoxCollider3DComponent>()) {
    Entity e{id, &scene};
    const auto &c = e.GetComponent<BoxCollider3DComponent>();
    add(e, c, [&](WorldShape &s, const glm::vec3 &scale) {
      s.Box = true;
      s.Rotation = s.Rotation * glm::quat(glm::radians(c.Rotation));
      s.HalfExtents = c.Size * scale;
    });
  }
  for (auto id : registry.view<SphereCollider3DComponent>()) {
    Entity e{id, &scene};
    const auto &c = e.GetComponent<SphereCollider3DComponent>();
    add(e, c, [&](WorldShape &s, const glm::vec3 &scale) { s.Radius = c.Radius * std::max({scale.x, scale.y, scale.z}); });
  }
  for (auto id : registry.view<CapsuleCollider3DComponent>()) {
    Entity e{id, &scene};
    const auto &c = e.GetComponent<CapsuleCollider3DComponent>();
    add(e, c, [&](WorldShape &s, const glm::vec3 &scale) {
      s.Radius = c.Radius * std::max(scale.x, scale.z);
      s.HalfHeight = c.HalfHeight * scale.y;
    });
  }
  std::unordered_set<uint64_t> meshes; // (cached meshes of objects that are gone are dropped)
  for (auto id : registry.view<MeshCollider3DComponent>()) {
    Entity e{id, &scene};
    meshes.insert((uint64_t)e.GetUUID());
    const auto &c = e.GetComponent<MeshCollider3DComponent>();
    AssetHandle handle = c.Mesh;
    if (!handle && e.HasComponent<MeshRendererComponent>())
      handle = e.GetComponent<MeshRendererComponent>().Mesh;
    Ref<Mesh> mesh = c.Active ? MeshLibrary::Get(handle) : nullptr;
    if (!mesh || mesh->GetVertices().empty())
      continue;
    add(e, c, [&](WorldShape &s, const glm::vec3 &) {
      // (the offset as the physics engine takes it: scaled, turned with the object)
      const glm::mat4 world = glm::translate(glm::mat4(1.0f), s.Center) * glm::mat4_cast(s.Rotation) *
                              glm::scale(glm::mat4(1.0f), ScaleOf(e));
      MeshCache &cache = s_MeshCache[(uint64_t)e.GetUUID()];
      if (cache.Mesh != handle || cache.World != world) {
        cache.Mesh = handle;
        cache.World = world;
        cache.Triangles.clear();
        const auto &v = mesh->GetVertices();
        const auto &idx = mesh->GetIndices();
        cache.Min = glm::vec3(FLT_MAX);
        cache.Max = glm::vec3(-FLT_MAX);
        auto put = [&](uint32_t i) {
          const glm::vec3 p = glm::vec3(world * glm::vec4(v[i].Position, 1.0f));
          cache.Triangles.push_back(p);
          cache.Min = glm::min(cache.Min, p);
          cache.Max = glm::max(cache.Max, p);
        };
        if (!idx.empty()) {
          for (size_t i = 0; i + 2 < idx.size(); i += 3)
            if (idx[i] < v.size() && idx[i + 1] < v.size() && idx[i + 2] < v.size()) {
              put(idx[i]);
              put(idx[i + 1]);
              put(idx[i + 2]);
            }
        } else {
          for (uint32_t i = 0; i + 2 < (uint32_t)v.size(); i += 3) {
            put(i);
            put(i + 1);
            put(i + 2);
          }
        }
        cache.BuildGrid();
      }
      s.Mesh = &cache;
      s.BoundsMin = cache.Min;
      s.BoundsMax = cache.Max;
    });
  }
  for (auto it = s_MeshCache.begin(); it != s_MeshCache.end();)
    it = meshes.contains(it->first) ? std::next(it) : s_MeshCache.erase(it);
  return shapes;
}

bool NearBounds(const WorldShape &s, const glm::vec3 &a, const glm::vec3 &b, float radius) {
  const glm::vec3 lo = glm::min(a, b) - radius, hi = glm::max(a, b) + radius;
  return !glm::any(glm::greaterThan(s.BoundsMin, hi)) && !glm::any(glm::lessThan(s.BoundsMax, lo));
}

glm::vec3 OutwardNormal(const glm::vec3 &from, const glm::vec3 &point, const WorldShape &s) {
  glm::vec3 d = from - point;
  if (glm::dot(d, d) < 1e-10f)
    d = from - s.Center;
  return glm::dot(d, d) > 1e-10f ? glm::normalize(d) : glm::vec3(0.0f, 1.0f, 0.0f);
}

} // namespace

std::vector<Hit> Overlap(Scene &scene, const glm::vec3 &a, const glm::vec3 &b, float radius, const Options &options) {
  CE_PROFILE_FUNCTION();
  std::vector<Hit> hits;
  for (const WorldShape &s : Collect(scene, options)) {
    if (s.Mesh && !NearBounds(s, a, b, radius))
      continue;
    float t = 0.0f;
    glm::vec3 nearest;
    const float d = SegmentDistance(s, a, b, t, nearest, radius);
    if (d > radius)
      continue;
    // Several colliders on one object: the deepest.
    const glm::vec3 at = glm::mix(a, b, t);
    Hit hit{s.Entity, nearest, OutwardNormal(at, nearest, s), radius - d};
    auto same = std::find_if(hits.begin(), hits.end(), [&](const Hit &h) { return h.Entity == s.Entity; });
    if (same == hits.end())
      hits.push_back(hit);
    else if (hit.Distance > same->Distance)
      *same = hit;
  }
  std::sort(hits.begin(), hits.end(), [](const Hit &x, const Hit &y) { return x.Distance > y.Distance; });
  return hits;
}

bool SphereCast(Scene &scene, const glm::vec3 &from, const glm::vec3 &to, float radius, const Options &options, Hit &out) {
  CE_PROFILE_FUNCTION();
  bool found = false;
  float best = 2.0f;
  glm::vec3 nearest;
  for (const WorldShape &s : Collect(scene, options)) {
    if (s.Mesh) {
      // A mesh isn't convex as a whole: the first touch over its triangles.
      if (!NearBounds(s, from, to, radius))
        continue;
      s.Mesh->ForTriangles(glm::min(from, to) - radius, glm::max(from, to) + radius, [&](const glm::vec3 *tri) {
        float u;
        glm::vec3 q;
        if (TriangleSegmentDistance(from, to, tri, u, q) > radius)
          return;
        auto dist = [&](float x, glm::vec3 &n) {
          const glm::vec3 p = glm::mix(from, to, x);
          n = ClosestOnTriangle(p, tri[0], tri[1], tri[2]);
          return glm::length(p - n);
        };
        float lo2 = 0.0f, hi2 = u;
        if (dist(0.0f, q) <= radius) {
          hi2 = 0.0f;
        } else {
          for (int k = 0; k < 40 && hi2 - lo2 > 1e-5f; ++k) {
            const float mid = 0.5f * (lo2 + hi2);
            if (dist(mid, q) <= radius)
              hi2 = mid;
            else
              lo2 = mid;
          }
        }
        if (hi2 < best) {
          best = hi2;
          const glm::vec3 center = glm::mix(from, to, hi2);
          dist(hi2, q);
          out = Hit{s.Entity, q, OutwardNormal(center, q, s), hi2};
          found = true;
        }
      });
      continue;
    }
    float tMin = 0.0f;
    if (SegmentDistance(s, from, to, tMin, nearest) > radius)
      continue;
    // Distance falls until tMin: the first t where it reaches `radius`.
    float lo = 0.0f, hi = tMin;
    if (PointDistance(s, from, nearest) <= radius) {
      hi = 0.0f;
    } else {
      for (int i = 0; i < 40 && hi - lo > 1e-5f; ++i) {
        const float mid = 0.5f * (lo + hi);
        if (PointDistance(s, glm::mix(from, to, mid), nearest) <= radius)
          hi = mid;
        else
          lo = mid;
      }
    }
    if (hi < best) {
      best = hi;
      const glm::vec3 center = glm::mix(from, to, hi);
      PointDistance(s, center, nearest);
      out = Hit{s.Entity, nearest, OutwardNormal(center, nearest, s), hi};
      found = true;
    }
  }
  return found;
}

} // namespace CatEngine::PhysicsQueries
