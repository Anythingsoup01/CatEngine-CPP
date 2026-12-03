// Network.h on platforms GameNetworkingSockets isn't built for yet (Android): always Offline.
// Starting a server or connecting says so and fails; everything else does nothing.
#include "cepch.h" // IWYU pragma: keep
#include "Network.h"

namespace CatEngine {

static void Unavailable() { CE_CLI_ERROR("Network: not available on this platform yet"); }

bool Network::StartServer(uint16_t, uint32_t) { Unavailable(); return false; }
bool Network::StartServer(const ServerConfig &) { Unavailable(); return false; }
bool Network::LoadServerConfig(const std::filesystem::path &, ServerConfig &) { return false; }
bool Network::SaveServerConfig(const std::filesystem::path &, const ServerConfig &) { return false; }
void Network::SetTransportFactory(NetworkTransportFactory) {}
const char *Network::GetTransportName() { return ""; }
Scope<NetworkTransport> CreateGameNetworkingSocketsTransport() { return nullptr; }
bool Network::Connect(const std::string &) { Unavailable(); return false; }
void Network::Stop() {}
Network::Mode Network::GetMode() { return Mode::Offline; }
bool Network::IsConnected() { return false; }
uint32_t Network::GetLocalClientID() { return kServer; }
std::vector<uint32_t> Network::GetClients() { return {}; }
void Network::Disconnect(uint32_t) {}
void Network::SetTickRate(int) {}
int Network::GetTickRate() { return 30; }
bool Network::PollEvent(Event &) { return false; }
bool Network::Send(uint32_t, const std::string &, const void *, size_t, bool) { return false; }
bool Network::SendToAll(const std::string &, const void *, size_t, bool, uint32_t) { return false; }
bool Network::Receive(Message &) { return false; }
UUID Network::Spawn(AssetHandle, const glm::vec3 &, const glm::vec3 &, uint32_t) { Unavailable(); return 0; }
void Network::SetOwner(UUID, uint32_t) {}
uint32_t Network::GetOwner(UUID) { return kServer; }
bool Network::HasAuthority(UUID) { return true; }
UUID Network::GetNetworkID(UUID object) { return object; }
UUID Network::FindByNetworkID(UUID networkID) { return networkID; }
Network::Stats Network::GetStats() { return {}; }
bool Network::RequestOwnership(UUID) { return true; }
void Network::ReleaseOwnership(UUID) {}
bool Network::IsControlling(UUID) { return true; } // (always offline: this peer drives everything)
bool Network::SendInput(UUID, const void *, size_t size, float) { return size <= kMaxInputBytes; }
bool Network::ReceiveInput(Input &) { return false; }
bool Network::PollCorrection(Correction &) { return false; }
Network::Stats Network::GetClientStats(uint32_t) { return {}; }
void Network::SetStatsOverlay(bool) {}
bool Network::IsStatsOverlayVisible() { return false; }
void Network::DrawStatsOverlay() {}
void Network::OnSceneStart(Scene &) {}
void Network::OnSceneStop(Scene &) {}
void Network::BeginFrame(Scene &) {}
void Network::EndFrame(Scene &) {}
Network::LaunchRequest Network::ParseCommandLine(int argc, char **argv) {
  LaunchRequest request;
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg = argv[i];
    request.Server |= arg == "--server" || arg == "--server-config";
    request.Headless |= arg == "--headless";
    if (arg == "--connect" && i + 1 < argc)
      request.Connect = argv[++i];
  }
  return request;
}
void Network::Start(const LaunchRequest &request) {
  if (request.Server || !request.Connect.empty())
    Unavailable();
}
void Network::StartFromCommandLine(int argc, char **argv) { Start(ParseCommandLine(argc, argv)); }
void Network::Shutdown() {}

} // namespace CatEngine
