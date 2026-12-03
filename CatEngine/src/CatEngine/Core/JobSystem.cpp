#include "cepch.h" // IWYU pragma: keep

#include "JobSystem.h"

#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace CatEngine::JobSystem {

namespace {

struct Pool {
  std::mutex Mutex;
  std::condition_variable Wake;
  std::deque<std::function<void()>> Jobs;
  std::vector<std::thread> Workers;
  bool Stopping = false;
};

Pool &GetPool() {
  static Pool s_Pool;
  return s_Pool;
}

void Work(Pool &pool) {
  while (true) {
    std::function<void()> job;
    {
      std::unique_lock<std::mutex> lock(pool.Mutex);
      pool.Wake.wait(lock, [&] { return pool.Stopping || !pool.Jobs.empty(); });
      if (pool.Stopping)
        return;
      job = std::move(pool.Jobs.front());
      pool.Jobs.pop_front();
    }
    CE_PROFILE_SCOPE("JobSystem::Job");
    job();
  }
}

} // namespace

uint32_t GetWorkerCount() { return std::max(1u, std::thread::hardware_concurrency() - 1); }

void Submit(std::function<void()> job) {
  Pool &pool = GetPool();
  {
    std::lock_guard<std::mutex> lock(pool.Mutex);
    if (pool.Stopping)
      return;
    pool.Jobs.push_back(std::move(job));
    if (pool.Workers.empty())
      for (uint32_t i = 0, n = GetWorkerCount(); i < n; ++i)
        pool.Workers.emplace_back([&pool] { Work(pool); });
  }
  pool.Wake.notify_one();
}

void Shutdown() {
  Pool &pool = GetPool();
  {
    std::lock_guard<std::mutex> lock(pool.Mutex);
    pool.Stopping = true;
    pool.Jobs.clear();
  }
  pool.Wake.notify_all();
  for (std::thread &t : pool.Workers)
    t.join();
  pool.Workers.clear();
}

} // namespace CatEngine::JobSystem
