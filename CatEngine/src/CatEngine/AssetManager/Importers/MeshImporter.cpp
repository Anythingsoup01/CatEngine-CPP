#include "cepch.h" // IWYU pragma: keep

#include "MeshImporter.h"

#include "CatEngine/Core/Buffer.h"
#include "CatEngine/Project/Project.h"
#include "CatEngine/Renderer/PolyMesh.h"

#define CGLTF_IMPLEMENTATION
#include <cgltf.h>
#include <glm/gtc/type_ptr.hpp>
#include <stb_image.h>

#if defined(__linux__)
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;
#endif

namespace CatEngine {

namespace {

std::string Lower(std::string s) {
  for (char &c : s)
    c = (char)std::tolower((unsigned char)c);
  return s;
}

// RGBA8 pixels (any format stb_image reads) as a texture. Flipped like every engine texture
// (row 0 at the bottom), so UVs are V-up.
Ref<Texture2D> MakeTexture(stbi_uc *pixels, int width, int height) {
  if (!pixels || width <= 0 || height <= 0) {
    stbi_image_free(pixels);
    return nullptr;
  }
  TextureSpecification spec;
  spec.Width = (uint32_t)width;
  spec.Height = (uint32_t)height;
  spec.Format = ImageFormat::RGBA8;
  spec.MinFilter = TextureParameter::Linear;
  spec.MagFilter = TextureParameter::Linear;
  spec.WrapOption = TextureWrapParameter::Repeat;
  Buffer data(pixels, (uint64_t)width * height * 4);
  stbi_image_free(pixels);
  Ref<Texture2D> texture = Texture2D::Create(spec, data);
  data.Release();
  return texture;
}

Ref<Texture2D> LoadTextureFile(const std::filesystem::path &path) {
  int w = 0, h = 0, channels = 0;
  stbi_set_flip_vertically_on_load(1);
  stbi_uc *pixels = stbi_load(path.string().c_str(), &w, &h, &channels, 4); // (before w and h are read)
  return MakeTexture(pixels, w, h);
}

Ref<Texture2D> LoadTextureMemory(const uint8_t *bytes, size_t size) {
  int w = 0, h = 0, channels = 0;
  stbi_set_flip_vertically_on_load(1);
  stbi_uc *pixels = stbi_load_from_memory(bytes, (int)size, &w, &h, &channels, 4); // (before w and h are read)
  return MakeTexture(pixels, w, h);
}

// ---- glTF ------------------------------------------------------------------------------------

Ref<Texture2D> GltfTexture(const cgltf_texture *texture, const std::filesystem::path &directory,
                           std::unordered_map<const cgltf_image *, Ref<Texture2D>> &cache) {
  if (!texture || !texture->image)
    return nullptr;
  const cgltf_image *image = texture->image;
  if (auto it = cache.find(image); it != cache.end())
    return it->second;
  Ref<Texture2D> result;
  if (image->buffer_view && image->buffer_view->buffer && image->buffer_view->buffer->data) {
    const uint8_t *bytes = (const uint8_t *)image->buffer_view->buffer->data + image->buffer_view->offset;
    result = LoadTextureMemory(bytes, image->buffer_view->size);
  } else if (image->uri && std::string_view(image->uri).rfind("data:", 0) != 0) {
    std::string uri = image->uri;
    cgltf_decode_uri(uri.data()); // %20 and friends
    uri.resize(std::strlen(uri.c_str()));
    result = LoadTextureFile(directory / uri);
  }
  cache[image] = result;
  return result;
}

Ref<Mesh> LoadGltf(const std::filesystem::path &path, std::string &error) {
  CE_PROFILE_FUNCTION();
  cgltf_options options{};
  cgltf_data *data = nullptr;
  const std::string file = path.string();
  if (cgltf_parse_file(&options, file.c_str(), &data) != cgltf_result_success) {
    error = "not a glTF file, or it couldn't be read";
    return nullptr;
  }
  std::unique_ptr<cgltf_data, decltype(&cgltf_free)> guard(data, cgltf_free);
  if (cgltf_load_buffers(&options, data, file.c_str()) != cgltf_result_success) {
    error = "its buffers (.bin) couldn't be loaded";
    return nullptr;
  }

  // Materials first: submeshes refer to them by index (one more at the end for "none").
  std::vector<MeshMaterial> materials;
  std::unordered_map<const cgltf_image *, Ref<Texture2D>> textures;
  for (cgltf_size m = 0; m < data->materials_count; ++m) {
    const cgltf_material &src = data->materials[m];
    MeshMaterial mat;
    mat.Name = src.name ? src.name : "Material " + std::to_string(m);
    if (src.has_pbr_metallic_roughness) {
      const auto &pbr = src.pbr_metallic_roughness;
      mat.BaseColor = glm::make_vec4(pbr.base_color_factor);
      mat.Metallic = pbr.metallic_factor;
      mat.Roughness = pbr.roughness_factor;
      mat.BaseColorTexture = GltfTexture(pbr.base_color_texture.texture, path.parent_path(), textures);
      mat.MetallicRoughnessTexture = GltfTexture(pbr.metallic_roughness_texture.texture, path.parent_path(), textures);
    }
    mat.NormalTexture = GltfTexture(src.normal_texture.texture, path.parent_path(), textures);
    if (src.normal_texture.texture)
      mat.NormalScale = src.normal_texture.scale;
    mat.OcclusionTexture = GltfTexture(src.occlusion_texture.texture, path.parent_path(), textures);
    if (src.occlusion_texture.texture)
      mat.OcclusionStrength = src.occlusion_texture.scale;
    mat.EmissiveTexture = GltfTexture(src.emissive_texture.texture, path.parent_path(), textures);
    mat.Emissive = glm::make_vec3(src.emissive_factor) *
                   (src.has_emissive_strength ? src.emissive_strength.emissive_strength : 1.0f);
    materials.push_back(std::move(mat));
  }
  const uint32_t defaultMaterial = (uint32_t)materials.size();
  materials.push_back({"Default"});

  // Every node's primitives, placed by its world transform, gathered per material.
  struct Part {
    std::vector<MeshVertex> Vertices;
    std::vector<uint32_t> Indices;
    std::string Name;
  };
  std::map<uint32_t, Part> parts;
  bool missingNormals = false;
  for (cgltf_size n = 0; n < data->nodes_count; ++n) {
    const cgltf_node &node = data->nodes[n];
    if (!node.mesh)
      continue;
    glm::mat4 world;
    cgltf_node_transform_world(&node, glm::value_ptr(world));
    const glm::mat3 normalMatrix = glm::transpose(glm::inverse(glm::mat3(world)));
    const bool flipped = glm::determinant(glm::mat3(world)) < 0.0f; // mirrored: winding reverses
    for (cgltf_size p = 0; p < node.mesh->primitives_count; ++p) {
      const cgltf_primitive &prim = node.mesh->primitives[p];
      if (prim.type != cgltf_primitive_type_triangles)
        continue; // points and lines aren't meshes
      const cgltf_accessor *positions = nullptr, *normals = nullptr, *uvs = nullptr;
      for (cgltf_size a = 0; a < prim.attributes_count; ++a) {
        const cgltf_attribute &attr = prim.attributes[a];
        if (attr.type == cgltf_attribute_type_position)
          positions = attr.data;
        else if (attr.type == cgltf_attribute_type_normal)
          normals = attr.data;
        else if (attr.type == cgltf_attribute_type_texcoord && attr.index == 0)
          uvs = attr.data;
      }
      if (!positions)
        continue;
      const uint32_t material = prim.material ? (uint32_t)(prim.material - data->materials) : defaultMaterial;
      Part &part = parts[material];
      if (part.Name.empty())
        part.Name = node.mesh->name ? node.mesh->name : (node.name ? node.name : "Mesh");
      const uint32_t base = (uint32_t)part.Vertices.size();
      missingNormals |= !normals;
      for (cgltf_size v = 0; v < positions->count; ++v) {
        MeshVertex vertex;
        float value[4] = {};
        cgltf_accessor_read_float(positions, v, value, 3);
        vertex.Position = glm::vec3(world * glm::vec4(value[0], value[1], value[2], 1.0f));
        if (normals) {
          cgltf_accessor_read_float(normals, v, value, 3);
          const glm::vec3 nrm = normalMatrix * glm::vec3(value[0], value[1], value[2]);
          vertex.Normal = glm::length(nrm) > 1e-12f ? glm::normalize(nrm) : glm::vec3(0, 1, 0);
        }
        if (uvs) {
          cgltf_accessor_read_float(uvs, v, value, 2);
          vertex.TexCoord = {value[0], 1.0f - value[1]}; // glTF's V points down
        }
        part.Vertices.push_back(vertex);
      }
      const cgltf_size count = prim.indices ? prim.indices->count : positions->count;
      for (cgltf_size i = 0; i + 2 < count; i += 3) {
        uint32_t tri[3];
        for (int k = 0; k < 3; ++k)
          tri[k] = base + (uint32_t)(prim.indices ? cgltf_accessor_read_index(prim.indices, i + k) : i + k);
        if (flipped)
          std::swap(tri[1], tri[2]);
        part.Indices.insert(part.Indices.end(), tri, tri + 3);
      }
    }
  }
  if (parts.empty()) {
    error = "it has no triangle meshes";
    return nullptr;
  }

  std::vector<MeshVertex> vertices;
  std::vector<uint32_t> indices;
  std::vector<SubMesh> submeshes;
  for (auto &[material, part] : parts) {
    const uint32_t base = (uint32_t)vertices.size();
    SubMesh sub;
    sub.Name = part.Name;
    sub.MaterialIndex = material;
    sub.IndexOffset = (uint32_t)indices.size();
    sub.IndexCount = (uint32_t)part.Indices.size();
    vertices.insert(vertices.end(), part.Vertices.begin(), part.Vertices.end());
    for (uint32_t i : part.Indices)
      indices.push_back(base + i);
    submeshes.push_back(sub);
  }
  Ref<Mesh> mesh = CreateRef<Mesh>(std::move(vertices), std::move(indices), std::move(submeshes), std::move(materials));
  if (missingNormals)
    mesh->ComputeNormals();
  return mesh;
}

// ---- OBJ -------------------------------------------------------------------------------------

std::unordered_map<std::string, MeshMaterial> LoadMtl(const std::filesystem::path &path) {
  std::unordered_map<std::string, MeshMaterial> out;
  std::ifstream in(path);
  MeshMaterial *current = nullptr;
  for (std::string line; std::getline(in, line);) {
    std::istringstream ss(line);
    std::string key;
    ss >> key;
    if (key == "newmtl") {
      std::string name;
      std::getline(ss >> std::ws, name);
      current = &out[name];
      current->Name = name;
    } else if (current && key == "Kd") {
      ss >> current->BaseColor.r >> current->BaseColor.g >> current->BaseColor.b;
    } else if (current && key == "d") {
      ss >> current->BaseColor.a;
    } else if (current && key == "map_Kd") {
      std::string file;
      std::getline(ss >> std::ws, file);
      if (const size_t space = file.rfind(' '); space != std::string::npos && file[0] == '-')
        file = file.substr(space + 1); // options (-s 1 1 1 file.png): the file is last
      current->BaseColorTexture = LoadTextureFile(path.parent_path() / file);
    }
  }
  return out;
}

Ref<Mesh> LoadObj(const std::filesystem::path &path, std::string &error) {
  CE_PROFILE_FUNCTION();
  std::ifstream in(path);
  if (!in) {
    error = "it couldn't be read";
    return nullptr;
  }
  std::vector<glm::vec3> positions, normals;
  std::vector<glm::vec2> uvs;
  std::unordered_map<std::string, MeshMaterial> library;
  std::vector<MeshMaterial> materials{{"Default"}};
  std::unordered_map<std::string, uint32_t> materialIndex;
  uint32_t material = 0;

  struct Part {
    std::vector<MeshVertex> Vertices;
    std::vector<uint32_t> Indices;
    std::unordered_map<std::string, uint32_t> Lookup; // "v/vt/vn" -> vertex
  };
  std::map<uint32_t, Part> parts;
  bool missingNormals = false;

  // "v", "v/vt", "v//vn", "v/vt/vn"; negative indices count from the end.
  auto resolve = [](int index, size_t size) -> int { return index < 0 ? (int)size + index : index - 1; };
  for (std::string line; std::getline(in, line);) {
    std::istringstream ss(line);
    std::string key;
    ss >> key;
    if (key == "v") {
      glm::vec3 p;
      ss >> p.x >> p.y >> p.z;
      positions.push_back(p);
    } else if (key == "vn") {
      glm::vec3 n;
      ss >> n.x >> n.y >> n.z;
      normals.push_back(n);
    } else if (key == "vt") {
      glm::vec2 t;
      ss >> t.x >> t.y;
      uvs.push_back(t);
    } else if (key == "mtllib") {
      std::string file;
      std::getline(ss >> std::ws, file);
      for (auto &[name, mat] : LoadMtl(path.parent_path() / file))
        library[name] = mat;
    } else if (key == "usemtl") {
      std::string name;
      std::getline(ss >> std::ws, name);
      if (auto it = materialIndex.find(name); it != materialIndex.end()) {
        material = it->second;
      } else {
        MeshMaterial mat = library.contains(name) ? library[name] : MeshMaterial{name};
        material = materialIndex[name] = (uint32_t)materials.size();
        materials.push_back(mat);
      }
    } else if (key == "f") {
      Part &part = parts[material];
      std::vector<uint32_t> corners;
      for (std::string corner; ss >> corner;) {
        if (auto it = part.Lookup.find(corner); it != part.Lookup.end()) {
          corners.push_back(it->second);
          continue;
        }
        int vi = 0, ti = 0, ni = 0;
        const size_t s1 = corner.find('/');
        vi = std::atoi(corner.substr(0, s1).c_str());
        if (s1 != std::string::npos) {
          const size_t s2 = corner.find('/', s1 + 1);
          const std::string t = corner.substr(s1 + 1, s2 == std::string::npos ? std::string::npos : s2 - s1 - 1);
          if (!t.empty())
            ti = std::atoi(t.c_str());
          if (s2 != std::string::npos)
            ni = std::atoi(corner.substr(s2 + 1).c_str());
        }
        MeshVertex v;
        const int p = resolve(vi, positions.size());
        if (p < 0 || p >= (int)positions.size())
          continue;
        v.Position = positions[p];
        if (ti) {
          const int t = resolve(ti, uvs.size());
          if (t >= 0 && t < (int)uvs.size())
            v.TexCoord = uvs[t];
        }
        if (ni) {
          const int n = resolve(ni, normals.size());
          if (n >= 0 && n < (int)normals.size())
            v.Normal = glm::normalize(normals[n]);
        } else {
          missingNormals = true;
        }
        const uint32_t index = (uint32_t)part.Vertices.size();
        part.Vertices.push_back(v);
        part.Lookup[corner] = index;
        corners.push_back(index);
      }
      for (size_t k = 1; k + 1 < corners.size(); ++k) // a polygon: a fan of triangles
        part.Indices.insert(part.Indices.end(), {corners[0], corners[k], corners[k + 1]});
    }
  }
  if (parts.empty()) {
    error = "it has no faces";
    return nullptr;
  }
  std::vector<MeshVertex> vertices;
  std::vector<uint32_t> indices;
  std::vector<SubMesh> submeshes;
  for (auto &[mat, part] : parts) {
    const uint32_t base = (uint32_t)vertices.size();
    submeshes.push_back({materials[mat].Name, (uint32_t)indices.size(), (uint32_t)part.Indices.size(), mat});
    vertices.insert(vertices.end(), part.Vertices.begin(), part.Vertices.end());
    for (uint32_t i : part.Indices)
      indices.push_back(base + i);
  }
  Ref<Mesh> mesh = CreateRef<Mesh>(std::move(vertices), std::move(indices), std::move(submeshes), std::move(materials));
  if (missingNormals)
    mesh->ComputeNormals();
  return mesh;
}

// ---- .blend (through Blender) ----------------------------------------------------------------

// Runs a program (no shell: arguments are passed as they are) and waits. True if it exited 0.
bool Run(const std::vector<std::string> &command, std::string &error) {
#if defined(__linux__)
  std::vector<char *> argv;
  std::vector<std::string> args = command;
  for (std::string &a : args)
    argv.push_back(a.data());
  argv.push_back(nullptr);
  posix_spawn_file_actions_t actions;
  posix_spawn_file_actions_init(&actions);
  // Blender is chatty: its output goes nowhere.
  posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
  posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
  pid_t pid = 0;
  const int spawned = posix_spawnp(&pid, argv[0], &actions, nullptr, argv.data(), environ);
  posix_spawn_file_actions_destroy(&actions);
  if (spawned != 0) {
    error = std::string("couldn't start ") + argv[0];
    return false;
  }
  int status = 0;
  waitpid(pid, &status, 0);
  if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
    error = "Blender couldn't export it (exit code " + std::to_string(WIFEXITED(status) ? WEXITSTATUS(status) : -1) + ")";
    return false;
  }
  return true;
#else
  (void)command;
  error = "converting .blend files is only supported on Linux so far";
  return false;
#endif
}

bool OnPath(const std::string &program) {
  const char *path = std::getenv("PATH");
  if (!path)
    return false;
  std::stringstream ss(path);
  std::error_code ec;
  for (std::string dir; std::getline(ss, dir, ':');)
    if (!dir.empty() && std::filesystem::exists(std::filesystem::path(dir) / program, ec))
      return true;
  return false;
}

Ref<Mesh> LoadBlend(const std::filesystem::path &path, std::string &error) {
  CE_PROFILE_FUNCTION();
  const std::vector<std::string> blender = MeshImporter::FindBlender();
  if (blender.empty()) {
    error = "it's a .blend file and Blender isn't installed (install it, set $CE_BLENDER to it, or export a "
            ".glb from Blender: File > Export > glTF 2.0)";
    return nullptr;
  }
  // The converted copy, kept beside the project's other build products and redone when the
  // .blend is newer.
  std::error_code ec;
  const std::filesystem::path cacheDir =
      (Project::GetActive() ? Project::GetAssetDirectory() : path.parent_path()) / ".cache" / "Blender";
  std::filesystem::create_directories(cacheDir, ec);
  const std::string key = std::to_string(std::hash<std::string>()(std::filesystem::absolute(path).string()));
  const std::filesystem::path glb = cacheDir / (path.stem().string() + "-" + key + ".glb");
  const bool stale = !std::filesystem::exists(glb, ec) ||
                     std::filesystem::last_write_time(glb, ec) < std::filesystem::last_write_time(path, ec);
  if (stale) {
    CE_API_INFO("Converting '{}' with Blender", path.filename().string());
    // The output path is an argument after "--", so nothing in it is read as Python.
    std::vector<std::string> command = blender;
    command.insert(command.end(),
                   {"--background", path.string(), "--python-expr",
                    "import bpy, sys; bpy.ops.export_scene.gltf(filepath=sys.argv[sys.argv.index('--') + 1], "
                    "export_format='GLB', export_apply=True, export_yup=True)",
                    "--", glb.string()});
    if (!Run(command, error) || !std::filesystem::exists(glb, ec)) {
      if (error.empty())
        error = "Blender didn't write the converted file";
      return nullptr;
    }
  }
  return LoadGltf(glb, error);
}

} // namespace

std::vector<std::string> MeshImporter::FindBlender() {
  if (const char *custom = std::getenv("CE_BLENDER"); custom && *custom)
    return {custom};
  if (OnPath("blender"))
    return {"blender"};
  std::error_code ec;
  for (const char *exports : {"/var/lib/flatpak/exports/bin/org.blender.Blender"})
    if (std::filesystem::exists(exports, ec))
      return {exports};
  if (const char *home = std::getenv("HOME"))
    if (std::filesystem::path user = std::filesystem::path(home) / ".local/share/flatpak/exports/bin/org.blender.Blender";
        std::filesystem::exists(user, ec))
      return {user.string()};
  return {};
}

Ref<Mesh> MeshImporter::LoadFile(const std::filesystem::path &path, std::string *error) {
  CE_PROFILE_FUNCTION();
  std::string why;
  Ref<Mesh> mesh;
  const std::string ext = Lower(path.extension().string());
  if (ext == ".gltf" || ext == ".glb")
    mesh = LoadGltf(path, why);
  else if (ext == ".obj")
    mesh = LoadObj(path, why);
  else if (ext == ".blend")
    mesh = LoadBlend(path, why);
  else if (ext == ".catmesh") { // made in the Mesh Editor
    PolyMesh poly;
    if (PolyMesh::Load(path, poly))
      mesh = poly.ToMesh();
    else
      why = "it couldn't be read";
  }
  else
    why = "'" + ext + "' isn't a mesh format CatEngine reads";
  if (!mesh && error)
    *error = why;
  return mesh;
}

Ref<Mesh> MeshImporter::ImportMesh(AssetHandle handle, Asset::MetaData &metaData) {
  CE_PROFILE_FUNCTION();
  return ConstImportMesh(handle, metaData);
}

Ref<Mesh> MeshImporter::ConstImportMesh(AssetHandle handle, const Asset::MetaData &metaData) {
  CE_PROFILE_FUNCTION();
  const std::filesystem::path path = metaData.SourceFilePath.is_absolute()
                                         ? metaData.SourceFilePath
                                         : Project::GetAssetDirectory() / metaData.SourceFilePath;
  std::string error;
  Ref<Mesh> mesh = LoadFile(path, &error);
  if (!mesh) {
    CE_API_ERROR("Couldn't import mesh '{}': {}", metaData.SourceFilePath.generic_string(), error);
    return nullptr;
  }
  CE_API_INFO("Imported mesh '{}': {} triangles, {} submeshes", metaData.AssetName, mesh->GetTriangleCount(),
              mesh->GetSubMeshes().size());
  mesh->SetAssetHandle(handle);
  return mesh;
}

} // namespace CatEngine
