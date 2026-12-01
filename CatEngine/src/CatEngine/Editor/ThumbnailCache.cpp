#include "cepch.h" // IWYU pragma: keep
#include "ThumbnailCache.h"

#include "CatEngine/AssetManager/AssetManager.h"
#include "CatEngine/Prefab/Prefab.h"
#include "CatEngine/Project/Project.h"
#include "CatEngine/Renderer/Framebuffer.h"
#include "CatEngine/Renderer/RenderCommand.h"
#include "CatEngine/Scene/Entity.h"

#include <glm/gtc/matrix_transform.hpp>

namespace CatEngine {

namespace {

struct Entry {
  Ref<Texture2D> Texture;
  int64_t SourceTime = -1;    // the source file time the texture was made from
  double LastChecked = -1e9;  // when the source time was last looked at
  bool Failed = false;        // nothing to draw: don't retry until the source changes
};

std::unordered_map<AssetHandle, Entry> s_Entries;
std::vector<AssetHandle> s_Pending;
std::unordered_map<AssetType, ThumbnailCache::RenderFn> s_Renderers;
Ref<Framebuffer> s_Framebuffer;

constexpr uint32_t kMagic = 0x42485443; // "CTHB"
constexpr uint32_t kFormatVersion = 1;

double Now() {
  CE_PROFILE_FUNCTION();
  static const auto start = std::chrono::steady_clock::now();
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

std::filesystem::path CachePath(AssetHandle handle) {
  CE_PROFILE_FUNCTION();
  return Project::GetAssetDirectory() / ".cache" / "thumbnails" / (std::to_string((uint64_t)handle) + ".thumb");
}

int64_t SourceTime(AssetHandle handle) {
  CE_PROFILE_FUNCTION();
  auto am = Project::GetActive()->GetEditorAssetManager();
  const auto &meta = am->GetMetaData(handle);
  std::error_code ec;
  const auto t = std::filesystem::last_write_time(Project::GetAssetDirectory() / meta.SourceFilePath, ec);
  return ec ? -1 : (int64_t)t.time_since_epoch().count();
}

Ref<Texture2D> MakeTexture(const std::vector<uint8_t> &rgba) {
  CE_PROFILE_FUNCTION();
  TextureSpecification spec;
  spec.Width = ThumbnailCache::kSize;
  spec.Height = ThumbnailCache::kSize;
  spec.Format = ImageFormat::RGBA8;
  spec.MinFilter = TextureParameter::Linear;
  spec.MagFilter = TextureParameter::Linear;
  spec.WrapOption = TextureWrapParameter::ClampToEdge; // unset (NONE) reached GL as an invalid enum
  Ref<Texture2D> texture = Texture2D::Create(spec);
  texture->SetData(Buffer((void *)rgba.data(), rgba.size()));
  return texture;
}

// The disk cache: a small header, then the pixels as rendered (bottom row first).
bool LoadFromDisk(AssetHandle handle, int64_t sourceTime, Entry &entry) {
  CE_PROFILE_FUNCTION();
  std::ifstream in(CachePath(handle), std::ios::binary);
  if (!in)
    return false;
  uint32_t magic = 0, version = 0, w = 0, h = 0;
  int64_t time = 0;
  in.read((char *)&magic, 4).read((char *)&version, 4).read((char *)&time, 8).read((char *)&w, 4).read((char *)&h, 4);
  if (!in || magic != kMagic || version != kFormatVersion || time != sourceTime || w != ThumbnailCache::kSize ||
      h != ThumbnailCache::kSize)
    return false;
  std::vector<uint8_t> rgba((size_t)w * h * 4);
  if (!in.read((char *)rgba.data(), (std::streamsize)rgba.size()))
    return false;
  entry.Texture = MakeTexture(rgba);
  entry.SourceTime = sourceTime;
  entry.Failed = false;
  return true;
}

void SaveToDisk(AssetHandle handle, int64_t sourceTime, const std::vector<uint8_t> &rgba) {
  CE_PROFILE_FUNCTION();
  std::error_code ec;
  std::filesystem::create_directories(CachePath(handle).parent_path(), ec);
  std::ofstream out(CachePath(handle), std::ios::binary | std::ios::trunc);
  const uint32_t w = ThumbnailCache::kSize, h = ThumbnailCache::kSize;
  out.write((const char *)&kMagic, 4).write((const char *)&kFormatVersion, 4).write((const char *)&sourceTime, 8);
  out.write((const char *)&w, 4).write((const char *)&h, 4).write((const char *)rgba.data(), (std::streamsize)rgba.size());
}

// Prefabs: the whole hierarchy, framed to fill the square, looking straight down -Z.
bool RenderPrefab(AssetHandle handle) {
  CE_PROFILE_FUNCTION();
  Ref<Prefab> prefab = AssetManager::GetAsset<Prefab>(handle);
  Ref<Scene> scene = prefab ? prefab->GetScene() : nullptr;
  if (!scene || scene->GetRootEntities().empty())
    return false;

  scene->PreparePreview(); // bounds need current transforms and UI layout
  glm::vec3 min, max;
  if (!scene->ComputeEntityBounds(scene->GetEntityByUUID(scene->GetRootEntities()[0]), true, min, max))
    return false;
  const glm::vec3 center = (min + max) * 0.5f;
  const float half = std::max(std::max(max.x - min.x, max.y - min.y) * 0.5f * 1.1f, 0.25f);

  RenderCommand::Clear({0.0f, 0.0f, 0.0f, 0.0f});
  scene->RenderPreview(glm::ortho(-half, half, -half, half, -1000.0f, 1000.0f),
                       glm::translate(glm::mat4(1.0f), glm::vec3(center.x, center.y, 0.0f)));
  return true;
}

} // namespace

void ThumbnailCache::RegisterRenderer(AssetType type, RenderFn fn) { CE_PROFILE_FUNCTION(); s_Renderers[type] = std::move(fn); }

Ref<Texture2D> ThumbnailCache::Get(AssetHandle handle) {
  CE_PROFILE_FUNCTION();
  if (!Project::GetActive() || !handle)
    return nullptr;
  if (s_Renderers.empty())
    RegisterRenderer(AssetType::Prefab, RenderPrefab); // built-ins

  Entry &entry = s_Entries[handle];
  // Look at the source file at most twice a second per asset.
  const double now = Now();
  if (now - entry.LastChecked > 0.5) {
    entry.LastChecked = now;
    const int64_t time = SourceTime(handle);
    if (time != entry.SourceTime) {
      if (!LoadFromDisk(handle, time, entry) &&
          std::find(s_Pending.begin(), s_Pending.end(), handle) == s_Pending.end())
        s_Pending.push_back(handle);
    }
  }
  return entry.Failed ? nullptr : entry.Texture;
}

void ThumbnailCache::Update() {
  CE_PROFILE_FUNCTION();
  if (s_Pending.empty() || !Project::GetActive())
    return;
  const AssetHandle handle = s_Pending.front();
  s_Pending.erase(s_Pending.begin());

  auto am = Project::GetActive()->GetEditorAssetManager();
  auto renderer = s_Renderers.find(am->GetAssetType(handle));
  if (renderer == s_Renderers.end())
    return;

  if (!s_Framebuffer) {
    FramebufferSpecification spec;
    spec.Attachments = {FramebufferTextureFormat::RGBA8, FramebufferTextureFormat::Depth};
    spec.Width = kSize;
    spec.Height = kSize;
    s_Framebuffer = Framebuffer::Create(spec);
  }

  Entry &entry = s_Entries[handle];
  const int64_t time = SourceTime(handle);
  s_Framebuffer->Bind();
  RenderCommand::Clear({0.0f, 0.0f, 0.0f, 0.0f});
  const bool drew = renderer->second(handle);
  std::vector<uint8_t> rgba;
  if (drew)
    s_Framebuffer->ReadColorPixels(0, rgba);
  s_Framebuffer->Unbind();

  entry.SourceTime = time;
  entry.Failed = !drew;
  if (drew) {
    entry.Texture = MakeTexture(rgba);
    SaveToDisk(handle, time, rgba);
  }
}

void ThumbnailCache::Clear() {
  CE_PROFILE_FUNCTION();
  s_Entries.clear();
  s_Pending.clear();
}

} // namespace CatEngine
