#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// A project's layers (Project Settings > Layers).
//
// Interaction layers: what an object is to physics. Each has a name (an object's Layer is one
// of them) and the layers it collides with (the matrix: symmetric, all by default). Render
// layers: what cameras draw. An object is on any of them; a camera's Culling Mask says which it
// draws. Slot 0 of each is "Default"; empty names are unused slots.
// ---------------------------------------------------------------------------------------------
struct LayerSettings {
  static constexpr int kCount = 32;
  std::array<std::string, kCount> Interaction{"Default"};
  std::array<uint32_t, kCount> Collides; // per interaction layer: the layers it collides with
  std::array<std::string, kCount> Render{"Default"};

  LayerSettings() { Collides.fill(0xFFFFFFFFu); }

  // An interaction layer's slot by name ("" is Default); -1 if there's none by that name.
  int InteractionIndex(const std::string &name) const {
    if (name.empty())
      return 0;
    for (int i = 0; i < kCount; ++i)
      if (Interaction[i] == name)
        return i;
    return -1;
  }
  // The slot for a name, made in the first free one if it's new (-1: all 32 are taken).
  int EnsureInteraction(const std::string &name) {
    if (int i = InteractionIndex(name); i >= 0)
      return i;
    for (int i = 1; i < kCount; ++i)
      if (Interaction[i].empty()) {
        Interaction[i] = name;
        return i;
      }
    return -1;
  }
  bool CollidesWith(int a, int b) const { return (Collides[a & 31] >> (b & 31)) & 1u; }
  void SetCollides(int a, int b, bool collide) { // (both ways)
    const uint32_t bitA = 1u << (a & 31), bitB = 1u << (b & 31);
    Collides[a & 31] = collide ? Collides[a & 31] | bitB : Collides[a & 31] & ~bitB;
    Collides[b & 31] = collide ? Collides[b & 31] | bitA : Collides[b & 31] & ~bitA;
  }
};

} // namespace CatEngine
