#pragma once

#include "CatEngine/AssetManager/Asset.h"
#include "CatEngine/AssetManager/Assets/Shader/ShaderAsset.h"

namespace CatEngine {

class ShaderImporter {
public:
  // Reads the .catshader and compiles it. A shader that doesn't compile still loads (so it can
  // be fixed in the Shader Editor); sprites using it draw with the built-in shader meanwhile.
  static Ref<ShaderAsset> ImportShader(AssetHandle handle, Asset::MetaData &metaData);
  static Ref<ShaderAsset> ConstImportShader(AssetHandle handle, const Asset::MetaData &metaData);
};

} // namespace CatEngine
