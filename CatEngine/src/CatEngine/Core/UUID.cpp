#include "cepch.h" // IWYU pragma: keep
#include "UUID.h"


namespace CatEngine {
static std::unordered_map<UUID, std::string> s_Map;

static void AddToMap() { CE_PROFILE_FUNCTION(); s_Map[UUID()] = "GameObject"; }

static std::random_device s_RandomDevice;
static std::mt19937_64 s_Engine(s_RandomDevice());
static std::uniform_int_distribution<uint64_t> s_UniformDistribution;

UUID::UUID() : m_UUID(s_UniformDistribution(s_Engine)) { CE_PROFILE_FUNCTION(); }
UUID::UUID(uint64_t uuid) : m_UUID(uuid) { CE_PROFILE_FUNCTION(); }
} // namespace CatEngine
