#pragma once

#include "CatEngine/Editor/EditorPanel.h"

#include "CatEngine/AssetManager/Assets/TextureAtlas/TextureAtlas.h"

namespace CatEngine {

class AtlasEditorPanel : public EditorPanel {
public:
  void OnImGuiRender(bool &isOpen) override;

  // Opens the panel on the given atlas asset.
  static void Open(AssetHandle atlasHandle);

  // The open atlas, the view (pan, zoom), Regions and the slice settings.
  void SaveState(YAML::Emitter &out) const override;
  void LoadState(const YAML::Node &state) override;

private:
  void FitToView(const glm::vec2 &canvasSize, const glm::vec2 &textureSize);
  void DrawSliceControls(Ref<TextureAtlas> &atlas, const glm::vec2 &texSize);

private:
  AssetHandle m_Atlas = 0;
  glm::vec2 m_Pan{0.0f};   // screen offset of the image's top-left, from the canvas origin
  float m_Zoom = 1.0f;
  bool m_FitPending = true;
  bool m_ShowRegions = true;

  AtlasGridSlice m_Slice;          // defaults: 32x32, replace existing
  bool m_ShowSlicePreview = true;
  bool m_Dirty = false;            // unsaved region changes
  bool m_ConfirmReplace = false;
};

}
