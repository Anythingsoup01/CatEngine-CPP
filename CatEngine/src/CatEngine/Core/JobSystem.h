#pragma once

#include <cstdint>
#include <functional>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// JobSystem: worker threads for work that needn't hold up the frame (building a mesh's levels
// of detail, say). Jobs run in the order given, several at once; they must not touch the scene,
// the renderer or anything else the main thread uses unguarded: they take copies of what they
// need and hand results back through something the main thread checks (an atomic flag).
//
// The workers start with the first job; Shutdown() (when the application ends) lets the
// running jobs finish and drops the ones not started.
// ---------------------------------------------------------------------------------------------
namespace JobSystem {

void Submit(std::function<void()> job);
uint32_t GetWorkerCount(); // (the machine's cores but one, at least one)
void Shutdown();

} // namespace JobSystem

} // namespace CatEngine
