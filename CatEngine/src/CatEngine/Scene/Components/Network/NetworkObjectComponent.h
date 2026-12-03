#pragma once

#include <cstdint>

namespace CatEngine {

// Who decides where a networked object is.
//   Server: the server moves it; clients show it (smoothed between the server's updates).
//   Owner:  the client that owns it moves it (a player's avatar: their head and hands); the server
//           takes its word and passes it on to everyone else.
//   Predicted: the server moves it, from what its owner sends (Network::SendInput); the owner
//           moves it at once from the same input, then corrects to the server's (prediction: a
//           player's own movement, with no lag and no trusting the client).
enum class NetworkAuthority : uint8_t { Server = 0, Owner = 1, Predicted = 2 };

// An object the network keeps the same on the server and every client (see Network/Network.h).
// Objects saved in a scene are matched by their ID (every peer loads the same scene); objects
// spawned while playing (Network::Spawn) are created on the clients by the server.
struct NetworkObjectComponent {
  bool SyncTransform = true;  // its position, rotation and scale are sent
  bool SyncScale = false;     // (scale too: most objects never change it)
  NetworkAuthority Authority = NetworkAuthority::Server;
  bool Interpolate = true;    // clients smooth between updates (off: jump to each one)

  // While playing (not saved): the client that owns it, 0 for the server.
  uint32_t Owner = 0;

  bool EditDirty = false;
  bool PrefabDirty = false;
};

} // namespace CatEngine
