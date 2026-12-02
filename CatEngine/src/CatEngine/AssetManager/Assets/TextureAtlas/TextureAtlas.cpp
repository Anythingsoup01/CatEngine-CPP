#include "cepch.h" // IWYU pragma: keep

#include "TextureAtlas.h"
#include "AtlasSerializer.h"

#include "CatEngine/AssetManager/AssetManager.h"
#include "CatEngine/Project/Project.h"
#include "CatEngine/Renderer/Texture.h"

namespace CatEngine {

constexpr bool kFlipV = true;

// Sprite Frame

Ref<Texture2D> LoadTexture(AssetHandle handle) {
  CE_PROFILE_FUNCTION();
  if (handle == 0 || !AssetManager::IsAssetHandleValid(handle) ||
      AssetManager::GetAssetType(handle) != AssetType::Texture2D)
    return nullptr;
  return AssetManager::GetAsset<Texture2D>(handle);
}

SpriteFrame ResolveSpriteFrame(AssetHandle texture, AssetHandle atlasHandle, const std::string &region) {
  CE_PROFILE_FUNCTION();
  SpriteFrame frame;

  // 1. Atlas region
  if (atlasHandle != 0 && !region.empty() && AssetManager::IsAssetHandleValid(atlasHandle) &&
      AssetManager::GetAssetType(atlasHandle) == AssetType::TextureAtlas) {
    if (Ref<TextureAtlas> atlas = AssetManager::GetAsset<TextureAtlas>(atlasHandle)) {
      const AtlasRegion *r = atlas->Find(region);
      AtlasUV uv;
      if (r && atlas->GetUV(*r, uv)) {
        if (Ref<Texture2D> tex = LoadTexture(atlas->GetTexture())) {
          frame.Texture = std::move(tex);
          frame.UVMin = uv.Min;
          frame.UVMax = uv.Max;
          frame.Pivot = r->Pivot;
          frame.PixelSize = glm::vec2(r->Size);
          frame.FromAtlas = true;
          return frame;
        }
      }
    }
  }

  // 2. Plain texture (also the fallback when the region was renamed, deleted or can't resolve)
  if (Ref<Texture2D> tex = LoadTexture(texture)) {
    frame.PixelSize = {(float)tex->GetWidth(), (float)tex->GetHeight()};
    frame.Texture = std::move(tex);
  }

  // 3. Nothing: null texture, full UVs
  return frame;
}

// ------------------------------------------------------------------ texture

void TextureAtlas::SetTexture(AssetHandle texture) {
  CE_PROFILE_FUNCTION();
  if (m_Texture == texture)
    return;
  m_Texture = texture;
  SyncTextureSize();
  MarkDirty();
}

bool TextureAtlas::SyncTextureSize() {
  CE_PROFILE_FUNCTION();
  glm::ivec2 size{0};
  if (m_Texture != 0 && AssetManager::IsAssetHandleValid(m_Texture) &&
      AssetManager::GetAssetType(m_Texture) == AssetType::Texture2D) {
    if (Ref<Texture2D> tex = AssetManager::GetAsset<Texture2D>(m_Texture))
      size = {(int)tex->GetWidth(), (int)tex->GetHeight()};
  }
  SetTextureSize(size);
  return HasValidTexture();
}

void TextureAtlas::SetTextureSize(glm::ivec2 size) {
  CE_PROFILE_FUNCTION();
  size = glm::max(size, glm::ivec2(0));
  if (m_TextureSize == size)
    return;
  m_TextureSize = size;
  for (auto &r : m_Regions)
    ClampToTexture(r);
  MarkDirty();
}

void TextureAtlas::SetHalfTexelInset(bool enabled) {
  CE_PROFILE_FUNCTION();
  if (m_HalfTexelInset == enabled)
    return;
  m_HalfTexelInset = enabled;
  MarkDirty();
}

// ------------------------------------------------------------------ helpers

void TextureAtlas::ClampToTexture(AtlasRegion &r) const {
  CE_PROFILE_FUNCTION();
  r.Size = glm::max(r.Size, glm::ivec2(0));
  if (!HasValidTexture())
    return;

  r.Pos = glm::clamp(r.Pos, glm::ivec2(0), m_TextureSize - glm::ivec2(1));
  r.Size = glm::min(r.Size, m_TextureSize - r.Pos);
}

std::string TextureAtlas::MakeUniqueName(std::string base, int ignoreIndex) const {
  CE_PROFILE_FUNCTION();
  if (base.empty())
    base = "Region";

  auto taken = [&](const std::string &n) {
    auto it = m_Lookup.find(n);
    return it != m_Lookup.end() && it->second != ignoreIndex;
  };

  if (!taken(base))
    return base;

  for (int i = 1; i < (int)kMaxRegions + 1; ++i) {
    std::string candidate = base + "_" + std::to_string(i);
    if (!taken(candidate))
      return candidate;
  }
  return base; // unreachable in practice
}

void TextureAtlas::RebuildLookup() {
  CE_PROFILE_FUNCTION();
  m_Lookup.clear();
  for (int i = 0; i < (int)m_Regions.size(); ++i)
    m_Lookup.emplace(m_Regions[i].Name, i); // first one wins if a loaded file has duplicates
}

// ------------------------------------------------------------------ regions

const AtlasRegion *TextureAtlas::GetRegion(int index) const {
  CE_PROFILE_FUNCTION();
  return (index >= 0 && index < (int)m_Regions.size()) ? &m_Regions[index] : nullptr;
}

int TextureAtlas::AddRegion(AtlasRegion region) {
  CE_PROFILE_FUNCTION();
  if (m_Regions.size() >= kMaxRegions)
    return kInvalidIndex;

  ClampToTexture(region);
  if (region.Size.x <= 0 || region.Size.y <= 0)
    return kInvalidIndex;

  region.Name = MakeUniqueName(std::move(region.Name));
  region.Pivot = glm::clamp(region.Pivot, glm::vec2(0.0f), glm::vec2(1.0f));
  region.Border = glm::max(region.Border, glm::ivec4(0));

  m_Regions.push_back(std::move(region));
  const int index = (int)m_Regions.size() - 1;
  m_Lookup.emplace(m_Regions[index].Name, index);
  MarkDirty();
  return index;
}

bool TextureAtlas::RemoveRegion(int index) {
  CE_PROFILE_FUNCTION();
  if (!GetRegion(index))
    return false;
  m_Regions.erase(m_Regions.begin() + index);
  RebuildLookup(); // indices after the removed one shifted
  MarkDirty();
  return true;
}

bool TextureAtlas::RenameRegion(int index, std::string_view newName) {
  CE_PROFILE_FUNCTION();
  AtlasRegion *r = (index >= 0 && index < (int)m_Regions.size()) ? &m_Regions[index] : nullptr;
  if (!r || newName.empty())
    return false;

  const std::string name(newName);
  if (name == r->Name)
    return true;

  auto it = m_Lookup.find(name);
  if (it != m_Lookup.end() && it->second != index)
    return false; // already used by another region

  r->Name = name;
  RebuildLookup();
  MarkDirty();
  return true;
}

bool TextureAtlas::SetRegionRect(int index, glm::ivec2 pos, glm::ivec2 size) {
  CE_PROFILE_FUNCTION();
  if (index < 0 || index >= (int)m_Regions.size())
    return false;

  AtlasRegion probe = m_Regions[index];
  probe.Pos = pos;
  probe.Size = size;
  ClampToTexture(probe);
  if (probe.Size.x <= 0 || probe.Size.y <= 0)
    return false;

  m_Regions[index] = std::move(probe);
  MarkDirty();
  return true;
}

bool TextureAtlas::SetRegionPivot(int index, glm::vec2 pivot) {
  CE_PROFILE_FUNCTION();
  if (index < 0 || index >= (int)m_Regions.size())
    return false;
  m_Regions[index].Pivot = glm::clamp(pivot, glm::vec2(0.0f), glm::vec2(1.0f));
  MarkDirty();
  return true;
}

bool TextureAtlas::SetRegionBorder(int index, glm::ivec4 border) {
  CE_PROFILE_FUNCTION();
  if (index < 0 || index >= (int)m_Regions.size())
    return false;
  AtlasRegion &r = m_Regions[index];
  border = glm::max(border, glm::ivec4(0));
  // Borders can't be bigger than the region itself (left + right <= width, top + bottom <= height).
  border.x = std::min(border.x, r.Size.x);
  border.z = std::min(border.z, r.Size.x - border.x);
  border.y = std::min(border.y, r.Size.y);
  border.w = std::min(border.w, r.Size.y - border.y);
  r.Border = border;
  MarkDirty();
  return true;
}

void TextureAtlas::ClearRegions() {
  CE_PROFILE_FUNCTION();
  if (m_Regions.empty())
    return;
  m_Regions.clear();
  m_Lookup.clear();
  MarkDirty();
}

std::vector<AtlasRegion> TextureAtlas::PreviewGrid(const AtlasGridSlice &s) const {
  CE_PROFILE_FUNCTION();
  std::vector<AtlasRegion> out;
  if (!HasValidTexture() || s.CellSize.x <= 0 || s.CellSize.y <= 0)
    return out;

  const glm::ivec2 offset = glm::max(s.Offset, glm::ivec2(0));
  const glm::ivec2 spacing = glm::max(s.Spacing, glm::ivec2(0));
  const glm::ivec2 stride = s.CellSize + spacing;

  int cols = s.Columns > 0 ? s.Columns : (m_TextureSize.x - offset.x + spacing.x) / stride.x;
  int rows = s.Rows > 0 ? s.Rows : (m_TextureSize.y - offset.y + spacing.y) / stride.y;
  if (cols <= 0 || rows <= 0 || (size_t)cols * (size_t)rows > kMaxRegions)
    return out;

  const std::string prefix = s.Prefix.empty() ? "Sprite" : s.Prefix;
  int index = 0;
  for (int r = 0; r < rows; ++r) {
    for (int c = 0; c < cols; ++c) {
      AtlasRegion reg;
      reg.Pos = offset + stride * glm::ivec2(c, r);
      reg.Size = s.CellSize;

      // Off the texture: skip the cell. The row continues, then the next row starts.
      if (reg.Pos.x + reg.Size.x > m_TextureSize.x || reg.Pos.y + reg.Size.y > m_TextureSize.y)
        continue;

      reg.Name = prefix + "_" + std::to_string(index++); // contiguous, no gaps from skipped cells
      out.push_back(std::move(reg));
    }
  }
  return out;
}

int TextureAtlas::FindIndex(std::string_view name) const {
  CE_PROFILE_FUNCTION();
  auto it = m_Lookup.find(std::string(name));
  return it != m_Lookup.end() ? it->second : kInvalidIndex;
}

const AtlasRegion *TextureAtlas::Find(std::string_view name) const {
  CE_PROFILE_FUNCTION();
  return GetRegion(FindIndex(name));
}

// ------------------------------------------------------------------ UVs

bool TextureAtlas::GetUV(const AtlasRegion &r, AtlasUV &out) const {
  CE_PROFILE_FUNCTION();
  if (!HasValidTexture() || r.Size.x <= 0 || r.Size.y <= 0)
    return false;

  const glm::vec2 ts{(float)m_TextureSize.x, (float)m_TextureSize.y};
  const glm::vec2 inset = m_HalfTexelInset ? glm::vec2(0.5f) / ts : glm::vec2(0.0f);

  const float x0 = r.Pos.x / ts.x;
  const float x1 = (r.Pos.x + r.Size.x) / ts.x;
  const float yTop = r.Pos.y / ts.y;
  const float yBottom = (r.Pos.y + r.Size.y) / ts.y;

  out.Min.x = x0 + inset.x;
  out.Max.x = x1 - inset.x;

  if (kFlipV) {
    out.Min.y = (1.0f - yBottom) + inset.y;
    out.Max.y = (1.0f - yTop) - inset.y;
  } else {
    out.Min.y = yTop + inset.y;
    out.Max.y = yBottom - inset.y;
  }

  // A 1 px region with an inset would invert. Collapse to its centre instead.
  if (out.Max.x < out.Min.x) out.Min.x = out.Max.x = (out.Min.x + out.Max.x) * 0.5f;
  if (out.Max.y < out.Min.y) out.Min.y = out.Max.y = (out.Min.y + out.Max.y) * 0.5f;
  return true;
}

bool TextureAtlas::GetUV(int index, AtlasUV &out) const {
  CE_PROFILE_FUNCTION();
  const AtlasRegion *r = GetRegion(index);
  return r && GetUV(*r, out);
}

bool TextureAtlas::GetUV(std::string_view name, AtlasUV &out) const {
  CE_PROFILE_FUNCTION();
  const AtlasRegion *r = Find(name);
  return r && GetUV(*r, out);
}

// ------------------------------------------------------------------ slicing

int TextureAtlas::SliceGrid(const AtlasGridSlice &s) {
CE_PROFILE_FUNCTION();
std::vector<AtlasRegion> cells = PreviewGrid(s);
  if (cells.empty())
    return 0; // nothing fit: existing regions stay untouched

  if (s.ReplaceExisting)
    ClearRegions();

  int created = 0;
  for (AtlasRegion &cell : cells)
    if (AddRegion(std::move(cell)) != kInvalidIndex)
      ++created;

  MarkDirty();
  return created;
}

// ------------------------------------------------------------------ validation

std::vector<std::string> TextureAtlas::Validate() const {
  CE_PROFILE_FUNCTION();
  std::vector<std::string> problems;

  if (m_Texture == 0)
    problems.push_back("No texture assigned.");
  else if (!HasValidTexture())
    problems.push_back("Texture size is unknown (texture missing or not loaded).");

  std::unordered_map<std::string, int> seen;
  for (int i = 0; i < (int)m_Regions.size(); ++i) {
    const AtlasRegion &r = m_Regions[i];
    const std::string label = "Region " + std::to_string(i) + " '" + r.Name + "'";

    if (r.Name.empty())
      problems.push_back(label + ": empty name.");
    if (r.Size.x <= 0 || r.Size.y <= 0)
      problems.push_back(label + ": zero size.");

    if (HasValidTexture() &&
        (r.Pos.x < 0 || r.Pos.y < 0 ||
         r.Pos.x + r.Size.x > m_TextureSize.x || r.Pos.y + r.Size.y > m_TextureSize.y))
      problems.push_back(label + ": extends outside the texture.");

    auto [it, inserted] = seen.emplace(r.Name, i);
    if (!inserted)
      problems.push_back(label + ": duplicate of region " + std::to_string(it->second) + ".");
  }
  return problems;
}

void TextureAtlas::MarkDirty() {
  CE_PROFILE_FUNCTION();
  auto assetManager = Project::GetActive()->GetEditorAssetManager();
  assetManager->MarkDirty(m_Handle);
}

AssetHandle CreateNewAtlas(const std::filesystem::path &dir, const std::string &name, AssetHandle texture) {
  CE_PROFILE_FUNCTION();
  std::filesystem::path path = dir / (name + ".cattextureatlas");
  for (int i = 1; std::filesystem::exists(path); ++i)
    path = dir / (name + "_" + std::to_string(i) + ".cattextureatlas");
  // The texture goes in the atlas file (where an atlas reads it from), not only its metadata.
  Ref<TextureAtlas> atlas = CreateRef<TextureAtlas>();
  if (texture != 0)
    atlas->SetTextureQuiet(texture);
  if (!AtlasSerializer::Serialize(path, atlas))
    return 0;
  return Project::GetActive()->GetEditorAssetManager()->ImportNewAsset(path, [&](Asset::MetaData &m) { m.RootTexture = texture; });
}

bool SetAtlasTexture(AssetHandle atlasHandle, AssetHandle texture) {
  CE_PROFILE_FUNCTION();
  auto am = Project::GetActive()->GetEditorAssetManager();
  if (am->GetAssetType(atlasHandle) != AssetType::TextureAtlas) return false;
  if (texture != 0 && am->GetAssetType(texture) != AssetType::Texture2D) return false;
  auto atlas = std::static_pointer_cast<TextureAtlas>(am->GetAsset(atlasHandle));
  if (!atlas) return false;
  am->GetMetaData(atlasHandle).RootTexture = texture; // the metadata file stores it
  atlas->SetTexture(texture);                        // marks the atlas modified
  return am->SaveAsset(atlasHandle);
}

} // namespace CatEngine
