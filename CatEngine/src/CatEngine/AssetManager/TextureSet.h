#pragma once

#include "CatEngine/AssetManager/Asset.h"

#include <utility>
#include <vector>

namespace CatEngine {

class Material;

// ---------------------------------------------------------------------------------------------
// A texture and its material maps, found by name beside its image:
//
//   Brick.png                    the colour (also Brick_BaseColor.png)
//   Brick_Normal.png             Brick_MetallicRoughness.png   Brick_Occlusion.png
//   Brick_Emission.png           Brick_Height.png
//
// What the Texture Editor and the Mesh Editor's painter write. The Assets panel shows a
// texture's maps inside it, and a material given the texture as its colour gets them too.
// ---------------------------------------------------------------------------------------------
struct TextureSet {
  AssetHandle BaseColor = 0;
  AssetHandle Normal = 0, MetallicRoughness = 0, Occlusion = 0, Emission = 0, Height = 0;

  bool HasMaps() const { return Normal || MetallicRoughness || Occlusion || Emission || Height; }
  // The maps there are, named ("Normal"...), in a fixed order.
  std::vector<std::pair<const char *, AssetHandle>> Maps() const;

  // The set whose colour is `texture` (only it, if it has no maps).
  static TextureSet Find(AssetHandle texture);
  // If `texture` is a map of some set (Brick_Normal with a Brick beside it): that set's colour.
  static AssetHandle BaseOf(AssetHandle texture);

  // `material`'s colour texture becomes `texture`, and its map slots take the texture's maps.
  // Slots the previous colour's maps were in are cleared when the new one has none.
  static void ApplyTo(Material &material, AssetHandle texture, AssetHandle previous);
};

} // namespace CatEngine
