#pragma once

#include "CatEngine/Core/Core.h"

#include <cstdint>
#include <functional>
#include <string>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// How bytes get between machines: what Network (Network.h) runs on. Network owns the game's
// side (clients, objects, messages); a transport only opens connections and carries messages,
// reliable or not, over them. The engine's is GameNetworkingSockets over plain UDP to an address
// (GameNetworkingSocketsTransport.cpp): self-hosted, no Steam account or relay. Another one (a
// library of your own, a test loopback) plugs in with Network::SetTransportFactory.
//
// Everything is called from the main thread. A connection is a number the transport chooses
// (never 0) that stays the same until it's closed.
// ---------------------------------------------------------------------------------------------
class NetworkTransport {
public:
  using Connection = uint32_t;
  static constexpr Connection kNone = 0;

  enum class EventType {
    Incoming,  // (server) someone asks to connect: Network calls Accept or Close
    Connected, // the connection is open (both sides)
    Closed,    // the other side closed it, or it was lost (Reason says which)
  };
  struct Event {
    EventType Type = EventType::Connected;
    Connection Conn = kNone;
    std::string Description; // who it is ("UDP 1.2.3.4:5678")
    std::string Reason;      // why it closed
  };
  using EventHandler = std::function<void(const Event &)>;
  using MessageHandler = std::function<void(Connection, const uint8_t *data, size_t size)>;

  struct ConnectionStats {
    int PingMs = 0;
    float InBytesPerSecond = 0.0f, OutBytesPerSecond = 0.0f;
    float Quality = 1.0f; // packets arriving, 0..1 (-1: not known yet)
  };

  virtual ~NetworkTransport() = default;
  virtual const char *GetName() const = 0;

  // Server: accepts connections on a port (every address of this machine).
  virtual bool Listen(uint16_t port) = 0;
  virtual void StopListening() = 0;
  virtual bool Accept(Connection connection) = 0;

  // Client: one connection to a server ("host", "host:port", "1.2.3.4:port", "[::1]:port";
  // `defaultPort` when it names none). kNone if it can't (the address is unknown...).
  virtual Connection Connect(const std::string &address, uint16_t defaultPort) = 0;

  // `linger`: what's still queued (reliable) is sent before it closes.
  virtual void Close(Connection connection, const std::string &reason, bool linger) = 0;

  // Reliable: arrives, in order. Unreliable: may not, may come out of order; keep these
  // small (a packet: ~1100 bytes).
  virtual bool Send(Connection connection, const void *data, size_t size, bool reliable) = 0;

  // What happened since the last call: events, then the messages that arrived, in order.
  virtual void Poll(const EventHandler &onEvent, const MessageHandler &onMessage) = 0;

  virtual ConnectionStats GetStats(Connection connection) = 0;
};

using NetworkTransportFactory = std::function<Scope<NetworkTransport>()>;

// The engine's own transport (GameNetworkingSockets): null where it isn't built (Android).
Scope<NetworkTransport> CreateGameNetworkingSocketsTransport();

} // namespace CatEngine
