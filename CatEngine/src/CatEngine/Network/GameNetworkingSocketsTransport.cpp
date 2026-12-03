// The engine's network transport: Valve's GameNetworkingSockets, over plain UDP to an address.
// Connections are encrypted; no Steam account, Steam client or relay is involved (self-hosted).
#include "cepch.h" // IWYU pragma: keep
#include "NetworkTransport.h"

#include <steam/isteamnetworkingutils.h>
#include <steam/steamnetworkingsockets.h>

#include <algorithm>
#include <cstdlib>
#include <deque>
#include <vector>

#ifndef _WIN32
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#endif

namespace CatEngine {

namespace {

class GameNetworkingSocketsTransport;
GameNetworkingSocketsTransport *s_Instance = nullptr; // (its status callback has no user pointer)
int s_Users = 0;                                      // transports alive: the library runs while there are any

void DebugOutput(ESteamNetworkingSocketsDebugOutputType type, const char *message) {
  if (type <= k_ESteamNetworkingSocketsDebugOutputType_Error)
    CE_CLI_ERROR("Network: {}", message);
  else if (type == k_ESteamNetworkingSocketsDebugOutputType_Warning)
    CE_CLI_WARN("Network: {}", message);
}

// "host[:port]" -> an address, by name too (getaddrinfo).
bool Resolve(const std::string &text, uint16_t defaultPort, SteamNetworkingIPAddr &out) {
  out.Clear();
  if (out.ParseString(text.c_str())) {
    if (out.m_port == 0)
      out.m_port = defaultPort;
    return true;
  }
  std::string host = text, port = std::to_string(defaultPort);
  // "name:port" (one colon; more would be an IPv6 address, which ParseString took above).
  if (const size_t colon = text.rfind(':'); colon != std::string::npos && text.find(':') == colon) {
    host = text.substr(0, colon);
    port = text.substr(colon + 1);
  }
  if (host.empty())
    return false;
  if (out.ParseString(host.c_str())) {
    out.m_port = (uint16_t)std::atoi(port.c_str());
    return out.m_port != 0;
  }
#ifndef _WIN32
  addrinfo hints{}, *found = nullptr;
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_DGRAM;
  if (getaddrinfo(host.c_str(), port.c_str(), &hints, &found) != 0 || !found)
    return false;
  bool ok = false;
  for (addrinfo *a = found; a && !ok; a = a->ai_next) {
    if (a->ai_family == AF_INET) {
      const auto *in = (const sockaddr_in *)a->ai_addr;
      out.SetIPv4(ntohl(in->sin_addr.s_addr), ntohs(in->sin_port));
      ok = true;
    } else if (a->ai_family == AF_INET6) {
      const auto *in6 = (const sockaddr_in6 *)a->ai_addr;
      out.SetIPv6(in6->sin6_addr.s6_addr, ntohs(in6->sin6_port));
      ok = true;
    }
  }
  freeaddrinfo(found);
  return ok;
#else
  return false;
#endif
}

// A bad connection on one machine, for testing: $CATENGINE_NET_FAKE_LAG_MS delays and
// $CATENGINE_NET_FAKE_LOSS (percent) drops what this process sends.
void ApplyFakeConditions() {
  ISteamNetworkingUtils *utils = SteamNetworkingUtils();
  if (const char *lag = std::getenv("CATENGINE_NET_FAKE_LAG_MS"); lag && *lag) {
    const int ms = std::clamp(std::atoi(lag), 0, 5000);
    utils->SetGlobalConfigValueInt32(k_ESteamNetworkingConfig_FakePacketLag_Send, ms);
    CE_CLI_WARN("Network: sending {} ms late (CATENGINE_NET_FAKE_LAG_MS)", ms);
  }
  if (const char *loss = std::getenv("CATENGINE_NET_FAKE_LOSS"); loss && *loss) {
    const float percent = std::clamp((float)std::atof(loss), 0.0f, 100.0f);
    utils->SetGlobalConfigValueFloat(k_ESteamNetworkingConfig_FakePacketLoss_Send, percent);
    CE_CLI_WARN("Network: dropping {}% of what's sent (CATENGINE_NET_FAKE_LOSS)", percent);
  }
}

class GameNetworkingSocketsTransport final : public NetworkTransport {
public:
  static Scope<NetworkTransport> Create() {
    if (s_Users == 0) {
      SteamDatagramErrMsg error;
      if (!GameNetworkingSockets_Init(nullptr, error)) {
        CE_CLI_ERROR("Network: GameNetworkingSockets couldn't start: {}", error);
        return nullptr;
      }
      SteamNetworkingUtils()->SetDebugOutputFunction(k_ESteamNetworkingSocketsDebugOutputType_Warning, DebugOutput);
      ApplyFakeConditions();
    }
    ++s_Users;
    return Scope<NetworkTransport>(new GameNetworkingSocketsTransport());
  }

  ~GameNetworkingSocketsTransport() override {
    StopListening();
    for (HSteamNetConnection conn : m_Connections)
      m_Sockets->CloseConnection(conn, 0, "Closing", false);
    m_Sockets->DestroyPollGroup(m_Group);
    if (s_Instance == this)
      s_Instance = nullptr;
    if (--s_Users == 0)
      GameNetworkingSockets_Kill();
  }

  const char *GetName() const override { return "GameNetworkingSockets"; }

  bool Listen(uint16_t port) override {
    SteamNetworkingIPAddr address;
    address.Clear();
    address.m_port = port;
    const SteamNetworkingConfigValue_t option = StatusOption();
    m_Listen = m_Sockets->CreateListenSocketIP(address, 1, &option);
    return m_Listen != k_HSteamListenSocket_Invalid;
  }

  void StopListening() override {
    if (m_Listen != k_HSteamListenSocket_Invalid)
      m_Sockets->CloseListenSocket(m_Listen);
    m_Listen = k_HSteamListenSocket_Invalid;
  }

  bool Accept(Connection connection) override {
    if (m_Sockets->AcceptConnection(connection) != k_EResultOK)
      return false;
    m_Sockets->SetConnectionPollGroup(connection, m_Group);
    m_Connections.push_back(connection);
    return true;
  }

  Connection Connect(const std::string &address, uint16_t defaultPort) override {
    SteamNetworkingIPAddr server;
    if (!Resolve(address, defaultPort, server))
      return kNone;
    const SteamNetworkingConfigValue_t option = StatusOption();
    const HSteamNetConnection conn = m_Sockets->ConnectByIPAddress(server, 1, &option);
    if (conn == k_HSteamNetConnection_Invalid)
      return kNone;
    m_Sockets->SetConnectionPollGroup(conn, m_Group);
    m_Connections.push_back(conn);
    return conn;
  }

  void Close(Connection connection, const std::string &reason, bool linger) override {
    m_Sockets->CloseConnection(connection, 0, reason.empty() ? nullptr : reason.c_str(), linger);
    std::erase(m_Connections, connection);
  }

  bool Send(Connection connection, const void *data, size_t size, bool reliable) override {
    return m_Sockets->SendMessageToConnection(connection, data, (uint32_t)size,
                                              reliable ? k_nSteamNetworkingSend_Reliable
                                                       : k_nSteamNetworkingSend_UnreliableNoNagle,
                                              nullptr) == k_EResultOK;
  }

  void Poll(const EventHandler &onEvent, const MessageHandler &onMessage) override {
    s_Instance = this;
    m_Sockets->RunCallbacks(); // (fills m_Events)
    while (!m_Events.empty()) {
      Event e = std::move(m_Events.front());
      m_Events.pop_front();
      onEvent(e);
    }
    SteamNetworkingMessage_t *messages[64];
    for (;;) {
      const int count = m_Sockets->ReceiveMessagesOnPollGroup(m_Group, messages, 64);
      for (int i = 0; i < count; ++i) {
        onMessage(messages[i]->m_conn, (const uint8_t *)messages[i]->m_pData, (size_t)messages[i]->m_cbSize);
        messages[i]->Release();
      }
      if (count < 64)
        break;
    }
  }

  ConnectionStats GetStats(Connection connection) override {
    ConnectionStats stats;
    SteamNetConnectionRealTimeStatus_t status;
    if (m_Sockets->GetConnectionRealTimeStatus(connection, &status, 0, nullptr) != k_EResultOK)
      return stats;
    stats.PingMs = status.m_nPing;
    stats.InBytesPerSecond = status.m_flInBytesPerSec;
    stats.OutBytesPerSecond = status.m_flOutBytesPerSec;
    stats.Quality = status.m_flConnectionQualityLocal;
    return stats;
  }

private:
  GameNetworkingSocketsTransport() {
    m_Sockets = SteamNetworkingSockets();
    m_Group = m_Sockets->CreatePollGroup();
    s_Instance = this;
  }

  static SteamNetworkingConfigValue_t StatusOption() {
    SteamNetworkingConfigValue_t option;
    option.SetPtr(k_ESteamNetworkingConfig_Callback_ConnectionStatusChanged, (void *)OnStatusChanged);
    return option;
  }

  static void OnStatusChanged(SteamNetConnectionStatusChangedCallback_t *info) {
    GameNetworkingSocketsTransport *self = s_Instance;
    if (!self)
      return;
    Event e;
    e.Conn = info->m_hConn;
    e.Description = info->m_info.m_szConnectionDescription;
    switch (info->m_info.m_eState) {
    case k_ESteamNetworkingConnectionState_Connecting:
      // (Ours, going out, also passes through here: only the other side's are new.)
      if (info->m_info.m_hListenSocket == k_HSteamListenSocket_Invalid)
        return;
      e.Type = EventType::Incoming;
      break;
    case k_ESteamNetworkingConnectionState_Connected:
      e.Type = EventType::Connected;
      break;
    case k_ESteamNetworkingConnectionState_ClosedByPeer:
    case k_ESteamNetworkingConnectionState_ProblemDetectedLocally:
      e.Type = EventType::Closed;
      e.Reason = info->m_info.m_szEndDebug;
      // (Ours to free: the event still names it, but nothing more comes from it.)
      self->m_Sockets->CloseConnection(info->m_hConn, 0, nullptr, false);
      std::erase(self->m_Connections, info->m_hConn);
      break;
    default:
      return;
    }
    self->m_Events.push_back(std::move(e));
  }

  ISteamNetworkingSockets *m_Sockets = nullptr;
  HSteamListenSocket m_Listen = k_HSteamListenSocket_Invalid;
  HSteamNetPollGroup m_Group = k_HSteamNetPollGroup_Invalid;
  std::vector<HSteamNetConnection> m_Connections;
  std::deque<Event> m_Events;
};

} // namespace

Scope<NetworkTransport> CreateGameNetworkingSocketsTransport() { return GameNetworkingSocketsTransport::Create(); }

} // namespace CatEngine
