#include "cepch.h" // IWYU pragma: keep

#include "Layer.h"

namespace CatEngine {
Layer::Layer(const std::string &name) : m_DebugName(name) { CE_PROFILE_FUNCTION(); }
} // namespace CatEngine
