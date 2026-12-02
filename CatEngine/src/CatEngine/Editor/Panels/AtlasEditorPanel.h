#pragma once

#include "CatEngine/Editor/EditorPanel.h"

#include "CatEngine/AssetManager/Assets/TextureAtlas/AtlasSlicer.h"
#include "CatEngine/AssetManager/Assets/TextureAtlas/TextureAtlas.h"

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// The atlas editor: an atlas's texture with its regions, in three modes (the menu bar's Mode):
//   Grid    cut it into equal cells (empty cells can be skipped)
//   Smart   find the sprites by what's drawn: connected shapes, empty space left out
//   Edit    select, move, resize, rename and delete regions; drag on empty space for a new one
// The sidebar shows the mode's settings; the canvas pans (right / middle drag) and zooms (wheel).
// ---------------------------------------------------------------------------------------------
class AtlasEditorPanel : public EditorPanel {
public:
  void OnImGuiRender(bool &isOpen) override;

  // Opens the panel on the given atlas asset.
  static void Open(AssetHandle atlasHandle);

  // The open atlas, the view (pan, zoom), the mode and its settings.
  void SaveState(YAML::Emitter &out) const override;
  void LoadState(const YAML::Node &state) override;

  enum class Mode { Grid = 0, Smart, Edit };

private:
  void FitToView(const glm::vec2 &canvasSize, const glm::vec2 &textureSize);
  void DrawMenuBar(const Ref<TextureAtlas> &atlas);
  void DrawSidebar(const Ref<TextureAtlas> &atlas, const glm::vec2 &texSize);
  void DrawGridSettings(const Ref<TextureAtlas> &atlas);
  void DrawSmartSettings(const Ref<TextureAtlas> &atlas);
  void DrawRegionList(const Ref<TextureAtlas> &atlas);
  void DrawCanvas(const Ref<TextureAtlas> &atlas, const Ref<Texture2D> &texture, const glm::vec2 &texSize);
  void Save();

  // What a slice in the current mode would make (the preview, and what Slice applies).
  std::vector<AtlasRegion> PendingRegions(const Ref<TextureAtlas> &atlas);
  void ApplyRegions(const Ref<TextureAtlas> &atlas, std::vector<AtlasRegion> regions, bool replace);
  // The texture's pixels (rows top first), read from its image file once per texture.
  const AtlasSlicer::ContentMask *Mask(const Ref<TextureAtlas> &atlas);
  const std::vector<uint8_t> *Pixels(const Ref<TextureAtlas> &atlas, glm::ivec2 &size);

private:
  AssetHandle m_Atlas = 0;
  Mode m_Mode = Mode::Grid;
  glm::vec2 m_Pan{0.0f}; // screen offset of the image's top-left, from the canvas origin
  float m_Zoom = 1.0f;
  bool m_FitPending = true;
  bool m_ShowRegions = true;
  bool m_ShowLabels = true;
  bool m_ShowPreview = true;

  AtlasGridSlice m_Slice; // defaults: 32x32, replace existing
  bool m_SkipEmptyCells = true;
  SmartSliceSettings m_Smart;
  bool m_Dirty = false; // unsaved region changes
  bool m_ConfirmReplace = false;
  std::vector<AtlasRegion> m_ToApply; // waiting on "Replace regions?"

  // Edit mode
  int m_Selected = -1;
  enum class Drag { None, Move, Resize, Create } m_Drag = Drag::None;
  glm::ivec2 m_DragStart{0}, m_DragOrigin{0}, m_DragSize{0};
  std::string m_RenameBuffer;

  // The texture's pixels, for Smart and skipping empty cells.
  AssetHandle m_PixelsFor = 0;
  std::vector<uint8_t> m_Pixels;
  glm::ivec2 m_PixelsSize{0};
  std::unique_ptr<AtlasSlicer::ContentMask> m_Mask;
  int m_MaskThreshold = -1;
};

} // namespace CatEngine
