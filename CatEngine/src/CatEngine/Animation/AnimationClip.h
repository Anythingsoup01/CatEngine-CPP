#pragma once

#include "CatEngine/AssetManager/Asset.h"

#include <glm/glm.hpp>

#include <filesystem>
#include <string>
#include <vector>

namespace CatEngine {

class Entity;

// What a track animates. Values are up to four floats (a position's x y z, a colour's r g b a...).
enum class AnimProperty : uint8_t {
  Position = 0,    // Transform, local
  Rotation,        // Transform, local, degrees
  Scale,           // Transform, local
  Active,          // the object on (> 0.5) or off
  SpriteColor,     // Sprite Renderer
  SpriteRegion,    // Sprite Renderer: the atlas region (a frame-by-frame animation), keys hold names
  UIPosition,      // Rect Transform
  UISize,          // Rect Transform
  PanelColor,      // Panel
  TextColor,       // Text
  CanvasGroupAlpha,// Canvas Group
  Count
};
const char *AnimPropertyName(AnimProperty property);
int AnimPropertyComponents(AnimProperty property); // how many of the four floats it uses
bool AnimPropertyIsDiscrete(AnimProperty property); // jumps from key to key (no in-between)

// How a key moves to the next one.
enum class AnimInterpolation : uint8_t { Linear = 0, Step, EaseIn, EaseOut, EaseInOut };
const char *AnimInterpolationName(AnimInterpolation interpolation);

struct AnimKey {
  float Time = 0.0f;   // seconds
  glm::vec4 Value{0.0f};
  std::string Text;    // SpriteRegion: the region's name
  AnimInterpolation Interpolation = AnimInterpolation::Linear;
};

struct AnimTrack {
  std::string Path;    // the animated object, from the Animator's: "" itself, "Arm/Hand" a descendant by names
  AnimProperty Property = AnimProperty::Position;
  std::vector<AnimKey> Keys; // kept in time order
  bool Muted = false;  // (in the editor: left out)

  void SortKeys();
  // The value at `time` (before the first key: the first key's; after the last: the last's).
  bool Sample(float time, glm::vec4 &value, std::string &text) const;
};

// A set of tracks played together over time: a walk cycle, a door opening, a button's pulse.
class AnimationClip : public Asset {
public:
  static AssetType GetStaticType() { return AssetType::AnimationClip; }
  AssetType GetType() const override { return GetStaticType(); }

  float Duration = 1.0f; // seconds
  bool Loop = true;
  std::vector<AnimTrack> Tracks;

  // The time to sample for `time` since it started: wrapped when looping, held at the end otherwise.
  float WrapTime(float time) const;
  AnimTrack *FindTrack(const std::string &path, AnimProperty property);
};

namespace AnimationSerializer {
bool Serialize(const std::filesystem::path &path, const AnimationClip &clip);
bool Deserialize(const std::filesystem::path &path, AnimationClip &clip);
} // namespace AnimationSerializer

// A new, empty clip file in `dir`, imported. 0 on failure.
AssetHandle CreateNewAnimationClip(const std::filesystem::path &dir, const std::string &name);

// ---- Reading and writing the animated values on objects ----
namespace AnimBinding {
// The object a track's path names, from the animated one (an invalid Entity if there's none).
Entity Resolve(Entity root, const std::string &path);
// The path of `target` from `root` ("" for root itself; false if it isn't under it).
bool PathOf(Entity root, Entity target, std::string &path);
bool Has(Entity target, AnimProperty property); // the object has what the property animates
bool Read(Entity target, AnimProperty property, glm::vec4 &value, std::string &text);
void Write(Entity target, AnimProperty property, const glm::vec4 &value, const std::string &text);
} // namespace AnimBinding

} // namespace CatEngine
