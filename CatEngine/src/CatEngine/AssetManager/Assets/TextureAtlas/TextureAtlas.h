#pragma once

#include "CatEngine/AssetManager/Asset.h"
#include "CatEngine/Renderer/Texture.h"

#include <glm/glm.hpp>

namespace CatEngine {

// ImGui copies payloads by bytes, so no std::string: the region name goes in a fixed buffer.
struct AtlasRegionPayload {
  uint64_t Atlas = 0;
  char Name[120] = {};
};
inline constexpr const char *kAtlasRegionPayload = "ATLAS_REGION_ITEM";

struct SpriteFrame {
  Ref<Texture2D> Texture;       // null = draw with the default white texture
  glm::vec2 UVMin{0.0f};        // bottom-left, V up
  glm::vec2 UVMax{1.0f};        // top-right
  glm::vec2 Pivot{0.5f};        // normalized within the frame
  glm::vec2 PixelSize{0.0f};    // frame size in pixels (texture size when not from an atlas)
  bool FromAtlas = false;       // true only when the atlas region resolved
};

// Resolves what to draw for a sprite-like component.
//  - atlas + region set and valid -> that region of the atlas's root texture
//  - otherwise                    -> the whole plain texture
//  - otherwise                    -> an empty frame (null texture, full UVs)
SpriteFrame ResolveSpriteFrame(AssetHandle texture, AssetHandle atlas, const std::string &region);


struct AtlasRegion {
  std::string Name;
  glm::ivec2 Pos{0};      // top-left corner, image pixels (origin top-left)
  glm::ivec2 Size{0};     // pixels
  glm::vec2 Pivot{0.5f};  // normalized within the region (0,0 = bottom-left)
  glm::ivec4 Border{0};   // nine-slice: left, top, right, bottom, in pixels
};

struct AtlasUV {
  glm::vec2 Min{0.0f}; // bottom-left in texture space (V up)
  glm::vec2 Max{1.0f}; // top-right
};

struct AtlasGridSlice {
  glm::ivec2 CellSize{32, 32};
  glm::ivec2 Offset{0};   // margin before the first cell
  glm::ivec2 Spacing{0};  // gap between cells
  int Columns = 0;        // 0 = as many as fit
  int Rows = 0;           // 0 = as many as fit
  std::string Prefix = "Sprite";
  bool ReplaceExisting = true; // false = append to the current regions
};

class TextureAtlas : public Asset {
public:
  // Match your Asset pattern here (static type, virtual GetType).
  static AssetType GetStaticType() { return AssetType::TextureAtlas; }
  AssetType GetType() const override { return GetStaticType(); }

  // ---- Texture ----
  AssetHandle GetTexture() const { return m_Texture; }
  void SetTexture(AssetHandle texture); // also refreshes the cached size
  // The same, without marking the atlas modified (loading it, making a new one).
  void SetTextureQuiet(AssetHandle texture) {
    m_Texture = texture;
    SyncTextureSize();
  }
  // Re-reads the texture's pixel size. Call after the texture is reimported or finishes loading.
  bool SyncTextureSize();
  void SetTextureSize(glm::ivec2 size); // for tests and tools that know it already
  glm::ivec2 GetTextureSize() const { return m_TextureSize; }
  bool HasValidTexture() const { return m_TextureSize.x > 0 && m_TextureSize.y > 0; }

  // Half-texel inset keeps linear filtering from sampling a neighbouring region.
  // Turn it off for Nearest-filtered pixel art.
  bool GetHalfTexelInset() const { return m_HalfTexelInset; }
  void SetHalfTexelInset(bool enabled);

  // ---- Regions ----
  size_t GetRegionCount() const { return m_Regions.size(); }
  const std::vector<AtlasRegion> &GetRegions() const { return m_Regions; }
  const AtlasRegion *GetRegion(int index) const;

  // Returns the new index, or kInvalidIndex if the region is rejected (zero size, limit reached).
  // The name is made unique if needed ("Walk" -> "Walk_1").
  int AddRegion(AtlasRegion region);
  bool RemoveRegion(int index);
  bool RenameRegion(int index, std::string_view newName); // false if it's empty or already taken
  bool SetRegionRect(int index, glm::ivec2 pos, glm::ivec2 size);
  bool SetRegionPivot(int index, glm::vec2 pivot);
  bool SetRegionBorder(int index, glm::ivec4 border);
  void ClearRegions();

  std::vector<AtlasRegion> PreviewGrid(const AtlasGridSlice &slice) const;

  int FindIndex(std::string_view name) const; // kInvalidIndex if missing
  const AtlasRegion *Find(std::string_view name) const;

  // ---- UVs ----
  bool GetUV(int index, AtlasUV &out) const;
  bool GetUV(std::string_view name, AtlasUV &out) const;
  bool GetUV(const AtlasRegion &region, AtlasUV &out) const;

  // ---- Slicing ----
  // Returns the number of regions created. Needs a known texture size.
  int SliceGrid(const AtlasGridSlice &slice);

  // ---- Validation ----
  // Human-readable problems (empty list = healthy): out of bounds, zero size, duplicate names.
  std::vector<std::string> Validate() const;

private:
  void MarkDirty();
  void DrawSliceControls(Ref<TextureAtlas> &atlas, const glm::vec2 &texSize);
  void RebuildLookup();
  void ClampToTexture(AtlasRegion &region) const;
  std::string MakeUniqueName(std::string base, int ignoreIndex = kInvalidIndex) const;

public:
  static constexpr int kInvalidIndex = -1;
  static constexpr size_t kMaxRegions = 65536;

private:
  AssetHandle m_Texture = 0;
  glm::ivec2 m_TextureSize{0};
  bool m_HalfTexelInset = true;

  AtlasGridSlice m_Slice;          // defaults: 32x32, replace existing
  bool m_ShowSlicePreview = true;
  bool m_Dirty = false;            // unsaved region changes
  bool m_ConfirmReplace = false;

  std::vector<AtlasRegion> m_Regions;
  std::unordered_map<std::string, int> m_Lookup;
};

AssetHandle CreateNewAtlas(const std::filesystem::path &dir, const std::string &name, AssetHandle texture);

bool SetAtlasTexture(AssetHandle atlasHandle, AssetHandle texture);


} // namespace CatEngine
