#include "cepch.h" // IWYU pragma: keep

#include "PolyMesh.h"

#include "CatEngine/Core/Formatter.h"
#include "CatEngine/Project/Project.h"

#include <glm/gtc/constants.hpp>
#include <yaml-cpp/yaml.h>

namespace CatEngine {

namespace {

// Positions the same within this distance are one vertex when welding.
constexpr float kWeldDistance = 1e-5f;

struct QuantizedKey {
  int64_t X, Y, Z;
  bool operator==(const QuantizedKey &) const = default;
};
struct QuantizedKeyHash {
  size_t operator()(const QuantizedKey &k) const {
    return (size_t)(k.X * 73856093) ^ (size_t)(k.Y * 19349663) ^ (size_t)(k.Z * 83492791);
  }
};

QuantizedKey Quantize(const glm::vec3 &p) {
  return {(int64_t)std::llround(p.x / kWeldDistance), (int64_t)std::llround(p.y / kWeldDistance),
          (int64_t)std::llround(p.z / kWeldDistance)};
}

} // namespace

glm::vec3 PolyMesh::FaceNormal(const PolyFace &face) const {
  glm::vec3 n(0.0f);
  const size_t count = face.Corners.size();
  for (size_t i = 0; i < count; ++i) {
    const glm::vec3 &a = Positions[face.Corners[i].Vertex];
    const glm::vec3 &b = Positions[face.Corners[(i + 1) % count].Vertex];
    n += glm::vec3((a.y - b.y) * (a.z + b.z), (a.z - b.z) * (a.x + b.x), (a.x - b.x) * (a.y + b.y));
  }
  const float len = glm::length(n);
  return len > 1e-20f ? n / len : glm::vec3(0.0f, 1.0f, 0.0f);
}

glm::vec3 PolyMesh::FaceCenter(const PolyFace &face) const {
  glm::vec3 c(0.0f);
  for (const PolyCorner &corner : face.Corners)
    c += Positions[corner.Vertex];
  return face.Corners.empty() ? c : c / (float)face.Corners.size();
}

PolyMesh PolyMesh::FromMesh(const Mesh &mesh) {
  CE_PROFILE_FUNCTION();
  PolyMesh poly;
  poly.Materials = mesh.GetMaterials();
  if (poly.Materials.empty())
    poly.Materials.push_back({"Default"});

  // Weld: one vertex per position.
  std::unordered_map<QuantizedKey, uint32_t, QuantizedKeyHash> welded;
  std::vector<uint32_t> remap(mesh.GetVertices().size());
  for (size_t i = 0; i < mesh.GetVertices().size(); ++i) {
    const glm::vec3 &p = mesh.GetVertices()[i].Position;
    auto [it, added] = welded.try_emplace(Quantize(p), (uint32_t)poly.Positions.size());
    if (added)
      poly.Positions.push_back(p);
    remap[i] = it->second;
  }

  // Triangles, per submesh's material.
  const auto &indices = mesh.GetIndices();
  for (const SubMesh &sub : mesh.GetSubMeshes())
    for (uint32_t i = sub.IndexOffset; i + 2 < sub.IndexOffset + sub.IndexCount && i + 2 < indices.size(); i += 3) {
      PolyFace face;
      face.Material = sub.MaterialIndex;
      for (int k = 0; k < 3; ++k) {
        const uint32_t original = indices[i + k];
        face.Corners.push_back({remap[original], mesh.GetVertices()[original].TexCoord});
      }
      poly.Faces.push_back(std::move(face));
    }

  // Join flat triangle pairs into quads (what primitives and most models are made of): the pair
  // shares an edge, faces the same way, has the same material and the same UVs along that edge,
  // and makes a convex quad.
  std::unordered_map<uint64_t, std::vector<uint32_t>> edgeFaces; // undirected edge -> triangles
  auto key = [](uint32_t a, uint32_t b) { return a < b ? ((uint64_t)a << 32) | b : ((uint64_t)b << 32) | a; };
  for (uint32_t f = 0; f < poly.Faces.size(); ++f)
    for (int k = 0; k < 3; ++k)
      edgeFaces[key(poly.Faces[f].Corners[k].Vertex, poly.Faces[f].Corners[(k + 1) % 3].Vertex)].push_back(f);
  std::vector<bool> merged(poly.Faces.size(), false);
  std::vector<PolyFace> result;
  for (uint32_t f = 0; f < poly.Faces.size(); ++f) {
    if (merged[f])
      continue;
    const PolyFace &a = poly.Faces[f];
    const glm::vec3 na = poly.FaceNormal(a);
    bool joined = false;
    // Its longest edge first: a quad split in two shares its diagonal, the longest edge.
    std::array<int, 3> order{0, 1, 2};
    auto edgeLength = [&](int k) {
      return glm::length(poly.Positions[a.Corners[k].Vertex] - poly.Positions[a.Corners[(k + 1) % 3].Vertex]);
    };
    std::sort(order.begin(), order.end(), [&](int x, int y) { return edgeLength(x) > edgeLength(y); });
    for (int k : order) {
      const uint32_t v0 = a.Corners[k].Vertex, v1 = a.Corners[(k + 1) % 3].Vertex;
      for (uint32_t g : edgeFaces[key(v0, v1)]) {
        if (g == f || merged[g])
          continue;
        const PolyFace &b = poly.Faces[g];
        if (b.Material != a.Material || glm::dot(na, poly.FaceNormal(b)) < 0.9999f)
          continue;
        // b runs the shared edge the other way (v1 -> v0); its third corner is the quad's fourth.
        int bk = -1;
        for (int j = 0; j < 3; ++j)
          if (b.Corners[j].Vertex == v1 && b.Corners[(j + 1) % 3].Vertex == v0)
            bk = j;
        if (bk < 0)
          continue;
        const PolyCorner &bv1 = b.Corners[bk], &bv0 = b.Corners[(bk + 1) % 3], &opposite = b.Corners[(bk + 2) % 3];
        if (glm::length(bv1.UV - a.Corners[(k + 1) % 3].UV) > 1e-5f || glm::length(bv0.UV - a.Corners[k].UV) > 1e-5f)
          continue; // a UV seam runs along the edge
        PolyFace quad;
        quad.Material = a.Material;
        quad.Corners = {a.Corners[k], opposite, a.Corners[(k + 1) % 3], a.Corners[(k + 2) % 3]};
        // Convex: every turn the same way as the face.
        bool convex = true;
        for (int i = 0; i < 4 && convex; ++i) {
          const glm::vec3 &p0 = poly.Positions[quad.Corners[i].Vertex];
          const glm::vec3 &p1 = poly.Positions[quad.Corners[(i + 1) % 4].Vertex];
          const glm::vec3 &p2 = poly.Positions[quad.Corners[(i + 2) % 4].Vertex];
          convex = glm::dot(glm::cross(p1 - p0, p2 - p1), na) > 0.0f;
        }
        if (!convex)
          continue;
        result.push_back(std::move(quad));
        merged[f] = merged[g] = true;
        joined = true;
        break;
      }
      if (joined)
        break;
    }
    if (!joined) {
      result.push_back(a);
      merged[f] = true;
    }
  }
  poly.Faces = std::move(result);
  return poly;
}

std::vector<glm::vec3> PolyMesh::CornerNormals() const {
  CE_PROFILE_FUNCTION();
  // Each face's normal and area, and the faces around each vertex.
  std::vector<glm::vec3> faceNormals(Faces.size());
  std::vector<float> faceAreas(Faces.size());
  std::vector<std::vector<uint32_t>> vertexFaces(Positions.size());
  for (uint32_t f = 0; f < Faces.size(); ++f) {
    faceNormals[f] = FaceNormal(Faces[f]);
    glm::vec3 n(0.0f);
    const auto &c = Faces[f].Corners;
    for (size_t i = 0; i < c.size(); ++i)
      n += glm::cross(Positions[c[i].Vertex], Positions[c[(i + 1) % c.size()].Vertex]);
    faceAreas[f] = glm::length(n) * 0.5f;
    for (const PolyCorner &corner : Faces[f].Corners)
      if (corner.Vertex < Positions.size())
        vertexFaces[corner.Vertex].push_back(f);
  }
  const float smoothCos = std::cos(glm::radians(std::clamp(SmoothAngle, 0.0f, 180.0f)));
  std::vector<glm::vec3> out;
  for (uint32_t f = 0; f < Faces.size(); ++f)
    for (const PolyCorner &corner : Faces[f].Corners) {
      // Smooth across neighbours facing within the angle (area-weighted), else flat.
      glm::vec3 normal(0.0f);
      for (uint32_t other : vertexFaces[corner.Vertex])
        if (glm::dot(faceNormals[other], faceNormals[f]) >= smoothCos)
          normal += faceNormals[other] * std::max(faceAreas[other], 1e-12f);
      const float len = glm::length(normal);
      out.push_back(len > 1e-20f ? normal / len : faceNormals[f]);
    }
  return out;
}

void PolyMesh::Build(std::vector<MeshVertex> &vertices, std::vector<uint32_t> &indices,
                     std::vector<SubMesh> &submeshes) const {
  CE_PROFILE_FUNCTION();
  vertices.clear();
  indices.clear();
  submeshes.clear();
  const std::vector<glm::vec3> normals = CornerNormals();
  std::vector<size_t> firstCorner(Faces.size() + 1, 0);
  for (size_t f = 0; f < Faces.size(); ++f)
    firstCorner[f + 1] = firstCorner[f] + Faces[f].Corners.size();

  // Faces grouped by material, one submesh each.
  const uint32_t slots = std::max<uint32_t>(1, (uint32_t)Materials.size());
  for (uint32_t m = 0; m < slots; ++m) {
    SubMesh sub;
    sub.Name = m < Materials.size() ? Materials[m].Name : "Default";
    sub.MaterialIndex = m;
    sub.IndexOffset = (uint32_t)indices.size();
    for (uint32_t f = 0; f < Faces.size(); ++f) {
      const PolyFace &face = Faces[f];
      if (std::min(face.Material, slots - 1) != m || face.Corners.size() < 3)
        continue;
      const uint32_t base = (uint32_t)vertices.size();
      for (size_t k = 0; k < face.Corners.size(); ++k)
        vertices.push_back({Positions[face.Corners[k].Vertex], normals[firstCorner[f] + k], face.Corners[k].UV});
      // A fan from the first corner (faces are kept convex by the editing tools).
      for (uint32_t i = 1; i + 1 < face.Corners.size(); ++i)
        indices.insert(indices.end(), {base, base + i, base + i + 1});
    }
    sub.IndexCount = (uint32_t)indices.size() - sub.IndexOffset;
    if (sub.IndexCount > 0)
      submeshes.push_back(sub);
  }
}

Ref<Mesh> PolyMesh::ToMesh() const {
  CE_PROFILE_FUNCTION();
  std::vector<MeshVertex> vertices;
  std::vector<uint32_t> indices;
  std::vector<SubMesh> submeshes;
  Build(vertices, indices, submeshes);
  return CreateRef<Mesh>(std::move(vertices), std::move(indices), std::move(submeshes), Materials);
}

std::vector<int64_t> PolyMesh::RemoveUnused() {
  CE_PROFILE_FUNCTION();
  // Corners repeating the one before (a merge collapses them) go, then faces that are too small.
  for (PolyFace &face : Faces) {
    std::vector<PolyCorner> kept;
    for (const PolyCorner &c : face.Corners)
      if (kept.empty() || kept.back().Vertex != c.Vertex)
        kept.push_back(c);
    while (kept.size() > 1 && kept.front().Vertex == kept.back().Vertex)
      kept.pop_back();
    face.Corners = std::move(kept);
  }
  std::erase_if(Faces, [](const PolyFace &f) { return f.Corners.size() < 3; });

  std::vector<int64_t> remap(Positions.size(), -1);
  std::vector<glm::vec3> kept;
  for (PolyFace &face : Faces)
    for (PolyCorner &c : face.Corners) {
      if (remap[c.Vertex] < 0) {
        remap[c.Vertex] = (int64_t)kept.size();
        kept.push_back(Positions[c.Vertex]);
      }
      c.Vertex = (uint32_t)remap[c.Vertex];
    }
  Positions = std::move(kept);
  // Seams follow their vertices (or go with them).
  std::set<std::pair<uint32_t, uint32_t>> seams;
  for (const auto &[a, b] : Seams)
    if (a < remap.size() && b < remap.size() && remap[a] >= 0 && remap[b] >= 0 && remap[a] != remap[b])
      seams.insert(EdgeKey((uint32_t)remap[a], (uint32_t)remap[b]));
  Seams = std::move(seams);
  return remap;
}

AssetHandle CreateNewMesh(const std::filesystem::path &dir, const std::string &name, MeshPrimitive from) {
  CE_PROFILE_FUNCTION();
  Ref<Mesh> source = MeshLibrary::Get(MeshLibrary::GetPrimitiveHandle(from));
  if (!source)
    return 0;
  std::filesystem::path path = dir / (name + ".catmesh");
  std::error_code ec;
  for (int i = 1; std::filesystem::exists(path, ec); ++i)
    path = dir / (name + "_" + std::to_string(i) + ".catmesh");
  if (!PolyMesh::FromMesh(*source).Save(path))
    return 0;
  return Project::GetActive()->GetEditorAssetManager()->ImportNewAsset(path);
}

// ---- .catmesh ----------------------------------------------------------------------------------

bool PolyMesh::Save(const std::filesystem::path &path) const {
  CE_PROFILE_FUNCTION();
  YAML::Emitter out;
  out << YAML::BeginMap << YAML::Key << "Mesh" << YAML::Value << YAML::BeginMap;
  out << YAML::Key << "SmoothAngle" << YAML::Value << SmoothAngle;
  out << YAML::Key << "Materials" << YAML::Value << YAML::BeginSeq;
  for (const MeshMaterial &m : Materials) {
    out << YAML::BeginMap;
    out << YAML::Key << "Name" << YAML::Value << m.Name;
    out << YAML::Key << "BaseColor" << YAML::Value << m.BaseColor;
    out << YAML::Key << "Roughness" << YAML::Value << m.Roughness;
    out << YAML::Key << "Metallic" << YAML::Value << m.Metallic;
    out << YAML::EndMap;
  }
  out << YAML::EndSeq;
  // Compact: every number in flat lists (x y z per position; per face its material, corner
  // count, then vertex u v per corner).
  out << YAML::Key << "Positions" << YAML::Value << YAML::Flow << YAML::BeginSeq;
  for (const glm::vec3 &p : Positions)
    out << p.x << p.y << p.z;
  out << YAML::EndSeq;
  out << YAML::Key << "Faces" << YAML::Value << YAML::BeginSeq;
  for (const PolyFace &f : Faces) {
    out << YAML::Flow << YAML::BeginSeq << f.Material << (uint32_t)f.Corners.size();
    for (const PolyCorner &c : f.Corners)
      out << c.Vertex << c.UV.x << c.UV.y;
    out << YAML::EndSeq;
  }
  out << YAML::EndSeq;
  out << YAML::Key << "Seams" << YAML::Value << YAML::Flow << YAML::BeginSeq;
  for (const auto &[a, b] : Seams)
    out << a << b;
  out << YAML::EndSeq;
  out << YAML::EndMap << YAML::EndMap;

  std::filesystem::path temp = path;
  temp += ".tmp";
  {
    std::ofstream file(temp, std::ios::binary | std::ios::trunc);
    if (!file || !(file << out.c_str()) || !file.flush())
      return false;
  }
  std::error_code ec;
  std::filesystem::rename(temp, path, ec);
  return !ec;
}

bool PolyMesh::Load(const std::filesystem::path &path, PolyMesh &out) {
  CE_PROFILE_FUNCTION();
  YAML::Node root;
  try {
    root = YAML::LoadFile(path.string());
  } catch (const YAML::Exception &e) {
    CE_API_ERROR("Couldn't read '{}': {}", path.generic_string(), e.what());
    return false;
  }
  const YAML::Node node = root["Mesh"];
  if (!node)
    return false;
  try {
    PolyMesh mesh;
    mesh.SmoothAngle = node["SmoothAngle"].as<float>(30.0f);
    mesh.Materials.clear();
    for (const YAML::Node &m : node["Materials"]) {
      MeshMaterial material;
      material.Name = m["Name"].as<std::string>("Default");
      material.BaseColor = m["BaseColor"].as<glm::vec4>(glm::vec4(1.0f));
      material.Roughness = m["Roughness"].as<float>(0.6f);
      material.Metallic = m["Metallic"].as<float>(0.0f);
      mesh.Materials.push_back(material);
    }
    if (mesh.Materials.empty())
      mesh.Materials.push_back({"Default"});
    const YAML::Node positions = node["Positions"];
    for (size_t i = 0; i + 2 < positions.size(); i += 3)
      mesh.Positions.emplace_back(positions[i].as<float>(), positions[i + 1].as<float>(), positions[i + 2].as<float>());
    for (const YAML::Node &f : node["Faces"]) {
      if (f.size() < 2)
        continue;
      PolyFace face;
      face.Material = std::min(f[0].as<uint32_t>(), (uint32_t)mesh.Materials.size() - 1);
      const uint32_t count = f[1].as<uint32_t>();
      for (uint32_t c = 0; c < count && 2 + c * 3 + 2 < f.size(); ++c) {
        const uint32_t vertex = f[2 + c * 3].as<uint32_t>();
        if (vertex >= mesh.Positions.size())
          continue;
        face.Corners.push_back({vertex, {f[2 + c * 3 + 1].as<float>(), f[2 + c * 3 + 2].as<float>()}});
      }
      if (face.Corners.size() >= 3)
        mesh.Faces.push_back(std::move(face));
    }
    if (const YAML::Node seams = node["Seams"])
      for (size_t i = 0; i + 1 < seams.size(); i += 2) {
        const uint32_t a = seams[i].as<uint32_t>(), b = seams[i + 1].as<uint32_t>();
        if (a < mesh.Positions.size() && b < mesh.Positions.size() && a != b)
          mesh.Seams.insert(EdgeKey(a, b));
      }
    out = std::move(mesh);
  } catch (const YAML::Exception &e) {
    CE_API_ERROR("'{}' is malformed: {}", path.generic_string(), e.what());
    return false;
  }
  return true;
}

} // namespace CatEngine
