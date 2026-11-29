#pragma once

#include "TextureAtlas.h"

namespace CatEngine {

class AtlasSerializer {
public:
  static bool Serialize(const std::filesystem::path &path, const Ref<TextureAtlas> &atlas, const AssetHandle &textureHandle = 0);
  // Fills `atlas` (clearing existing regions). Returns false if the file is unreadable.
  static bool Deserialize(const std::filesystem::path &path, Ref<TextureAtlas> atlas);
};

} // namespace CatEngine
