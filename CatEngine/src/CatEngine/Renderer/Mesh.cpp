#include "cepch.h" // IWYU pragma: keep

#include "Mesh.h"

#include "CatEngine/AssetManager/AssetManager.h"
#include "CatEngine/Core/JobSystem.h"
#include "CatEngine/Renderer/Buffer.h"

#include <meshoptimizer.h>

#include <glm/gtc/constants.hpp>

namespace CatEngine {

Mesh::Mesh(std::vector<MeshVertex> vertices, std::vector<uint32_t> indices, std::vector<SubMesh> submeshes,
           std::vector<MeshMaterial> materials)
    : m_Vertices(std::move(vertices)), m_Indices(std::move(indices)), m_SubMeshes(std::move(submeshes)),
      m_Materials(std::move(materials)) {
  CE_PROFILE_FUNCTION();
  if (m_SubMeshes.empty())
    m_SubMeshes.push_back({"Mesh", 0, (uint32_t)m_Indices.size(), 0});
  if (m_Materials.empty())
    m_Materials.push_back({"Default"});
  for (SubMesh &s : m_SubMeshes)
    s.MaterialIndex = std::min<uint32_t>(s.MaterialIndex, (uint32_t)m_Materials.size() - 1);
  ComputeBounds();
}

void Mesh::Assign(std::vector<MeshVertex> vertices, std::vector<uint32_t> indices, std::vector<SubMesh> submeshes,
                  std::vector<MeshMaterial> materials) {
  CE_PROFILE_FUNCTION();
  m_Vertices = std::move(vertices);
  m_Indices = std::move(indices);
  m_SubMeshes = std::move(submeshes);
  m_Materials = std::move(materials);
  if (m_SubMeshes.empty())
    m_SubMeshes.push_back({"Mesh", 0, (uint32_t)m_Indices.size(), 0});
  if (m_Materials.empty())
    m_Materials.push_back({"Default"});
  for (SubMesh &s : m_SubMeshes)
    s.MaterialIndex = std::min<uint32_t>(s.MaterialIndex, (uint32_t)m_Materials.size() - 1);
  MarkDirty();
}

void Mesh::MarkDirty() {
  CE_PROFILE_FUNCTION();
  ComputeBounds();
  m_Uploaded = false;
  DropLods(); // (built again from the new triangles when next asked for)
}

void Mesh::DropLods() {
  m_LodBuild = nullptr; // (a build still running finishes into its own copy, unused)
  m_LodsBuilt = false;
  m_Lods.clear();
  m_LodArrays.clear();
}

void Mesh::ComputeBounds() {
  CE_PROFILE_FUNCTION();
  if (m_Vertices.empty()) {
    m_BoundsMin = m_BoundsMax = glm::vec3(0.0f);
    return;
  }
  m_BoundsMin = m_BoundsMax = m_Vertices.front().Position;
  for (const MeshVertex &v : m_Vertices) {
    m_BoundsMin = glm::min(m_BoundsMin, v.Position);
    m_BoundsMax = glm::max(m_BoundsMax, v.Position);
  }
}

void Mesh::ComputeNormals() {
  CE_PROFILE_FUNCTION();
  for (MeshVertex &v : m_Vertices)
    v.Normal = glm::vec3(0.0f);
  // Each triangle adds its area-weighted face normal to its corners.
  for (size_t i = 0; i + 2 < m_Indices.size(); i += 3) {
    MeshVertex &a = m_Vertices[m_Indices[i]], &b = m_Vertices[m_Indices[i + 1]], &c = m_Vertices[m_Indices[i + 2]];
    const glm::vec3 n = glm::cross(b.Position - a.Position, c.Position - a.Position);
    a.Normal += n;
    b.Normal += n;
    c.Normal += n;
  }
  for (MeshVertex &v : m_Vertices) {
    const float len = glm::length(v.Normal);
    v.Normal = len > 1e-12f ? v.Normal / len : glm::vec3(0.0f, 1.0f, 0.0f);
  }
  m_Uploaded = false;
}

void Mesh::Upload() {
  CE_PROFILE_FUNCTION();
  m_VertexArrays.clear();
  m_Uploaded = true;
  m_VertexBuffer = nullptr;
  m_LodArrays.clear(); // (they use the old vertex buffer)
  if (m_Vertices.empty() || m_Indices.empty())
    return;
  Ref<VertexBuffer> vertices =
      VertexBuffer::Create((float *)m_Vertices.data(), (uint32_t)(m_Vertices.size() * sizeof(MeshVertex)));
  m_VertexBuffer = vertices;
  vertices->SetLayout({
      {ShaderDataType::Vec3, "a_Position"},
      {ShaderDataType::Vec3, "a_Normal"},
      {ShaderDataType::Vec2, "a_TexCoord"},
  });
  for (const SubMesh &s : m_SubMeshes) {
    Ref<VertexArray> array = VertexArray::Create();
    array->AddVertexBuffer(vertices);
    const uint32_t count = std::min<uint32_t>(s.IndexCount, (uint32_t)m_Indices.size() - std::min<uint32_t>(s.IndexOffset, (uint32_t)m_Indices.size()));
    if (count > 0)
      array->SetIndexBuffer(IndexBuffer::Create(m_Indices.data() + s.IndexOffset, count));
    m_VertexArrays.push_back(count > 0 ? array : nullptr);
  }
}

const Ref<VertexArray> &Mesh::GetVertexArray(uint32_t submesh, uint32_t lod) {
  CE_PROFILE_FUNCTION();
  static const Ref<VertexArray> s_None;
  if (!m_Uploaded)
    Upload();
  if (submesh >= m_VertexArrays.size())
    return s_None;
  if (lod > 0) // (only asking for a level builds them)
    lod = std::min(lod, GetLodCount() - 1);
  if (lod == 0 || !m_VertexBuffer)
    return m_VertexArrays[submesh];
  if (m_LodArrays.empty()) {
    m_LodArrays.resize(m_Lods.size());
    for (size_t level = 0; level < m_Lods.size(); ++level)
      for (const std::vector<uint32_t> &indices : m_Lods[level]) {
        Ref<VertexArray> array;
        if (!indices.empty()) {
          array = VertexArray::Create();
          array->AddVertexBuffer(m_VertexBuffer);
          array->SetIndexBuffer(IndexBuffer::Create(const_cast<uint32_t *>(indices.data()), (uint32_t)indices.size()));
        }
        m_LodArrays[level].push_back(array);
      }
  }
  const auto &level = m_LodArrays[lod - 1];
  return submesh < level.size() && level[submesh] ? level[submesh] : m_VertexArrays[submesh];
}

uint32_t Mesh::GetLodCount() {
  if (m_LodBuild && m_LodBuild->Done) {
    m_Lods = std::move(m_LodBuild->Levels);
    m_LodBuild = nullptr;
    m_LodsBuilt = true;
    m_LodArrays.clear();
  }
  if (!m_LodsBuilt && !m_LodBuild) {
    constexpr size_t kMinTriangles = 64; // (fewer: not worth it)
    if (m_Indices.size() / 3 < kMinTriangles || m_Vertices.empty()) {
      m_LodsBuilt = true;
    } else {
      // A copy of what it needs: the mesh may change (or go) while it's being built.
      std::vector<float> positions;
      positions.reserve(m_Vertices.size() * 3);
      for (const MeshVertex &v : m_Vertices)
        positions.insert(positions.end(), {v.Position.x, v.Position.y, v.Position.z});
      std::vector<std::vector<uint32_t>> submeshes;
      for (const SubMesh &sub : m_SubMeshes) {
        const size_t begin = std::min<size_t>(sub.IndexOffset, m_Indices.size());
        const size_t end = std::min<size_t>(begin + sub.IndexCount, m_Indices.size());
        submeshes.emplace_back(m_Indices.begin() + begin, m_Indices.begin() + end);
      }
      Ref<LodBuild> build = CreateRef<LodBuild>();
      m_LodBuild = build;
      JobSystem::Submit([build, positions = std::move(positions), submeshes = std::move(submeshes)] {
        CE_PROFILE_SCOPE("Mesh LODs");
        const size_t vertexCount = positions.size() / 3;
        // Each level from the one before: about half its triangles, within a growing error
        // (relative to the mesh's size).
        constexpr float kErrors[Mesh::kMaxLods - 1] = {0.01f, 0.03f, 0.08f};
        std::vector<std::vector<uint32_t>> previous = submeshes;
        for (uint32_t level = 0; level < Mesh::kMaxLods - 1; ++level) {
          std::vector<std::vector<uint32_t>> next(previous.size());
          size_t before = 0, after = 0;
          for (size_t s = 0; s < previous.size(); ++s) {
            const std::vector<uint32_t> &source = previous[s];
            before += source.size();
            if (source.size() < 3) {
              next[s] = source;
              after += source.size();
              continue;
            }
            std::vector<uint32_t> simplified(source.size());
            const size_t target = std::max<size_t>(source.size() / 2 / 3 * 3, 3);
            const size_t count = meshopt_simplify(simplified.data(), source.data(), source.size(), positions.data(), vertexCount,
                                                  sizeof(float) * 3, target, kErrors[level], meshopt_SimplifyLockBorder, nullptr);
            simplified.resize(count);
            // (simplified away entirely, a tiny part far off: it keeps its last level instead)
            next[s] = count >= 3 ? std::move(simplified) : source;
            after += next[s].size();
          }
          if (after > before * 9 / 10)
            break; // (it can't get much simpler: no more levels)
          build->Levels.push_back(next);
          previous = std::move(next);
        }
        build->Done = true;
      });
    }
  }
  return 1 + (uint32_t)m_Lods.size();
}

// ---- MeshLibrary -----------------------------------------------------------------------------

namespace {

// Tagged like engine assets (EditorAssetManager::EngineAssetHandle), so they can't collide with
// a project's random handles: 0xCA7E 0001 0000 000N.
constexpr uint64_t kPrimitiveTag = 0xCA7E000100000000ull;

std::array<Ref<Mesh>, (size_t)MeshPrimitive::Count> &Primitives() {
  static std::array<Ref<Mesh>, (size_t)MeshPrimitive::Count> s_Meshes;
  return s_Meshes;
}

void AddQuad(std::vector<MeshVertex> &v, std::vector<uint32_t> &i, const glm::vec3 &origin, const glm::vec3 &u,
             const glm::vec3 &w, const glm::vec3 &normal) {
  // Counter-clockwise seen from `normal` (the front face).
  const uint32_t base = (uint32_t)v.size();
  v.push_back({origin, normal, {0.0f, 0.0f}});
  v.push_back({origin + u, normal, {1.0f, 0.0f}});
  v.push_back({origin + u + w, normal, {1.0f, 1.0f}});
  v.push_back({origin + w, normal, {0.0f, 1.0f}});
  i.insert(i.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
}

} // namespace

AssetHandle MeshLibrary::GetPrimitiveHandle(MeshPrimitive primitive) {
  return primitive == MeshPrimitive::None ? AssetHandle(0) : AssetHandle(kPrimitiveTag | (uint64_t)primitive);
}

MeshPrimitive MeshLibrary::GetPrimitive(AssetHandle handle) {
  const uint64_t h = (uint64_t)handle;
  if ((h & 0xFFFFFFFF00000000ull) != kPrimitiveTag)
    return MeshPrimitive::None;
  const uint64_t n = h & 0xFFFFFFFFull;
  return n > 0 && n < (uint64_t)MeshPrimitive::Count ? (MeshPrimitive)n : MeshPrimitive::None;
}

const char *MeshLibrary::GetPrimitiveName(MeshPrimitive primitive) {
  switch (primitive) {
  case MeshPrimitive::Cube: return "Cube";
  case MeshPrimitive::Sphere: return "Sphere";
  case MeshPrimitive::Plane: return "Plane";
  case MeshPrimitive::Cylinder: return "Cylinder";
  case MeshPrimitive::Cone: return "Cone";
  default: return "None";
  }
}

Ref<Mesh> MeshLibrary::Get(AssetHandle handle) {
  CE_PROFILE_FUNCTION();
  if (!handle)
    return nullptr;
  if (const MeshPrimitive p = GetPrimitive(handle); p != MeshPrimitive::None) {
    Ref<Mesh> &mesh = Primitives()[(size_t)p];
    if (!mesh) {
      switch (p) {
      case MeshPrimitive::Cube: mesh = CreateCube(); break;
      case MeshPrimitive::Sphere: mesh = CreateSphere(); break;
      case MeshPrimitive::Plane: mesh = CreatePlane(); break;
      case MeshPrimitive::Cylinder: mesh = CreateCylinder(); break;
      case MeshPrimitive::Cone: mesh = CreateCone(); break;
      default: break;
      }
      if (mesh)
        mesh->SetAssetHandle(handle);
    }
    return mesh;
  }
  if (!Project::GetActive() || !AssetManager::IsAssetHandleValid(handle) ||
      AssetManager::GetAssetType(handle) != AssetType::Mesh)
    return nullptr;
  return AssetManager::GetAsset<Mesh>(handle);
}

void MeshLibrary::Shutdown() {
  CE_PROFILE_FUNCTION();
  for (Ref<Mesh> &mesh : Primitives())
    mesh.reset();
}

Ref<Mesh> MeshLibrary::CreateCube() {
  CE_PROFILE_FUNCTION();
  std::vector<MeshVertex> v;
  std::vector<uint32_t> i;
  const float h = 0.5f;
  AddQuad(v, i, {-h, -h, h}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1});    // front (+Z)
  AddQuad(v, i, {h, -h, -h}, {-1, 0, 0}, {0, 1, 0}, {0, 0, -1});  // back
  AddQuad(v, i, {h, -h, h}, {0, 0, -1}, {0, 1, 0}, {1, 0, 0});    // right
  AddQuad(v, i, {-h, -h, -h}, {0, 0, 1}, {0, 1, 0}, {-1, 0, 0});  // left
  AddQuad(v, i, {-h, h, h}, {1, 0, 0}, {0, 0, -1}, {0, 1, 0});    // top
  AddQuad(v, i, {-h, -h, -h}, {1, 0, 0}, {0, 0, 1}, {0, -1, 0});  // bottom
  return CreateRef<Mesh>(std::move(v), std::move(i));
}

Ref<Mesh> MeshLibrary::CreatePlane(uint32_t subdivisions) {
  CE_PROFILE_FUNCTION();
  subdivisions = std::max(1u, subdivisions);
  std::vector<MeshVertex> v;
  std::vector<uint32_t> i;
  const uint32_t n = subdivisions + 1;
  for (uint32_t z = 0; z < n; ++z)
    for (uint32_t x = 0; x < n; ++x) {
      const float u = (float)x / subdivisions, w = (float)z / subdivisions;
      v.push_back({{u - 0.5f, 0.0f, 0.5f - w}, {0, 1, 0}, {u, w}});
    }
  for (uint32_t z = 0; z < subdivisions; ++z)
    for (uint32_t x = 0; x < subdivisions; ++x) {
      const uint32_t a = z * n + x, b = a + 1, c = a + n + 1, d = a + n;
      i.insert(i.end(), {a, b, c, a, c, d});
    }
  return CreateRef<Mesh>(std::move(v), std::move(i));
}

Ref<Mesh> MeshLibrary::CreateSphere(uint32_t segments, uint32_t rings) {
  CE_PROFILE_FUNCTION();
  segments = std::max(3u, segments);
  rings = std::max(2u, rings);
  std::vector<MeshVertex> v;
  std::vector<uint32_t> i;
  const float r = 0.5f;
  for (uint32_t y = 0; y <= rings; ++y) {
    const float t = (float)y / rings;
    const float phi = t * glm::pi<float>(); // 0 at the top
    for (uint32_t x = 0; x <= segments; ++x) {
      const float s = (float)x / segments;
      const float theta = s * glm::two_pi<float>();
      const glm::vec3 n{std::sin(phi) * std::sin(theta), std::cos(phi), std::sin(phi) * std::cos(theta)};
      v.push_back({n * r, n, {s, 1.0f - t}});
    }
  }
  const uint32_t row = segments + 1;
  for (uint32_t y = 0; y < rings; ++y)
    for (uint32_t x = 0; x < segments; ++x) {
      const uint32_t a = y * row + x, b = a + row, c = b + 1, d = a + 1;
      if (y != 0)
        i.insert(i.end(), {a, b, d});
      if (y != rings - 1)
        i.insert(i.end(), {d, b, c});
    }
  return CreateRef<Mesh>(std::move(v), std::move(i));
}

Ref<Mesh> MeshLibrary::CreateCylinder(uint32_t segments) {
  CE_PROFILE_FUNCTION();
  segments = std::max(3u, segments);
  std::vector<MeshVertex> v;
  std::vector<uint32_t> i;
  const float r = 0.5f, h = 0.5f;
  // Side
  for (uint32_t x = 0; x <= segments; ++x) {
    const float s = (float)x / segments, a = s * glm::two_pi<float>();
    const glm::vec3 n{std::sin(a), 0.0f, std::cos(a)};
    v.push_back({{n.x * r, -h, n.z * r}, n, {s, 0.0f}});
    v.push_back({{n.x * r, h, n.z * r}, n, {s, 1.0f}});
  }
  for (uint32_t x = 0; x < segments; ++x) {
    const uint32_t a = x * 2, b = a + 1, c = a + 3, d = a + 2;
    i.insert(i.end(), {a, d, c, a, c, b});
  }
  // Caps
  for (int side = 0; side < 2; ++side) {
    const float y = side ? h : -h;
    const glm::vec3 n{0.0f, side ? 1.0f : -1.0f, 0.0f};
    const uint32_t center = (uint32_t)v.size();
    v.push_back({{0.0f, y, 0.0f}, n, {0.5f, 0.5f}});
    for (uint32_t x = 0; x <= segments; ++x) {
      const float a = (float)x / segments * glm::two_pi<float>();
      v.push_back({{std::sin(a) * r, y, std::cos(a) * r}, n, {0.5f + std::sin(a) * 0.5f, 0.5f + std::cos(a) * 0.5f}});
    }
    for (uint32_t x = 0; x < segments; ++x) {
      const uint32_t a = center + 1 + x, b = a + 1;
      if (side)
        i.insert(i.end(), {center, a, b});
      else
        i.insert(i.end(), {center, b, a});
    }
  }
  return CreateRef<Mesh>(std::move(v), std::move(i));
}

Ref<Mesh> MeshLibrary::CreateCone(uint32_t segments) {
  CE_PROFILE_FUNCTION();
  segments = std::max(3u, segments);
  std::vector<MeshVertex> v;
  std::vector<uint32_t> i;
  const float r = 0.5f, h = 0.5f;
  const float slope = r / (2.0f * h); // the side normal leans up by this much
  for (uint32_t x = 0; x < segments; ++x) {
    // A tip vertex per segment, so each side's normal is its own.
    const float a0 = (float)x / segments * glm::two_pi<float>();
    const float a1 = (float)(x + 1) / segments * glm::two_pi<float>();
    const float am = (a0 + a1) * 0.5f;
    const uint32_t base = (uint32_t)v.size();
    auto normal = [&](float a) { return glm::normalize(glm::vec3(std::sin(a), slope, std::cos(a))); };
    v.push_back({{std::sin(a0) * r, -h, std::cos(a0) * r}, normal(a0), {(float)x / segments, 0.0f}});
    v.push_back({{std::sin(a1) * r, -h, std::cos(a1) * r}, normal(a1), {(float)(x + 1) / segments, 0.0f}});
    v.push_back({{0.0f, h, 0.0f}, normal(am), {(x + 0.5f) / segments, 1.0f}});
    i.insert(i.end(), {base, base + 1, base + 2});
  }
  const uint32_t center = (uint32_t)v.size();
  v.push_back({{0.0f, -h, 0.0f}, {0, -1, 0}, {0.5f, 0.5f}});
  for (uint32_t x = 0; x <= segments; ++x) {
    const float a = (float)x / segments * glm::two_pi<float>();
    v.push_back({{std::sin(a) * r, -h, std::cos(a) * r}, {0, -1, 0}, {0.5f + std::sin(a) * 0.5f, 0.5f + std::cos(a) * 0.5f}});
  }
  for (uint32_t x = 0; x < segments; ++x)
    i.insert(i.end(), {center, center + 2 + x, center + 1 + x});
  return CreateRef<Mesh>(std::move(v), std::move(i));
}

} // namespace CatEngine
