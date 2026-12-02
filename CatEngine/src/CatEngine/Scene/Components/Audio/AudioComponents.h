#pragma once

#include "CatEngine/AssetManager/Asset.h"

#include <string>

namespace CatEngine {

// Plays an audio clip while the game runs, into a mixer bus. Spatial sounds come from the
// object's position and fade with distance from the listener.
struct AudioSourceComponent {
  AssetHandle Clip = 0;
  std::string Bus = "Master";
  float Volume = 1.0f;     // 0..1 (the bus sets the overall level)
  float Pitch = 1.0f;      // 1 = as recorded; 2 = an octave up (and twice as fast)
  bool Loop = false;
  bool PlayOnStart = true;
  bool Spatial = false;
  float MinDistance = 1.0f;  // full volume within this
  float MaxDistance = 50.0f; // no quieter beyond this
  bool EditDirty = false;
  bool PrefabDirty = false;
};

// Where the game hears from (its position and facing). Without one, the primary camera listens.
struct AudioListenerComponent {
  bool Active = true;
  bool EditDirty = false;
  bool PrefabDirty = false;
};

} // namespace CatEngine
