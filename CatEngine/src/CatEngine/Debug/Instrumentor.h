#pragma once

#include "CatEngine/Core/Log.h"

#include <atomic>
#include <chrono>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

// ---------------------------------------------------------------------------------------------
// The profiler: CE_PROFILE_FUNCTION() / CE_PROFILE_SCOPE("name") timings, written as Chrome
// trace files (open them in chrome://tracing or ui.perfetto.dev), one per phase of the run:
//   start     CatEngine-Startup.json    creating the application
//   update    CatEngine-Runtime.json    the main loop (Application::Run)
//   shutdown  CatEngine-Shutdown.json   tearing it down
//
// What's recorded is chosen on the command line (these arguments aren't passed on to the app):
//   --profile update                    the update's top levels (a shallow look)
//   --profile update/OnUpdate           from every function called OnUpdate down
//   --profile update/Scene::OnUpdate    ... only Scene's (Class::Call when a name is shared)
//   --profile start --profile shutdown  several phases (each may name its own call)
//   --profile none                      nothing
//   --profile-depth 3                   levels below the phase (or the call) to record (2)
//   --profile-frames 600                update: stop after this many frames
// With no --profile: every phase, shallow, and the update's first 300 frames.
//
// Drilling down: each session ends with a summary in the log (total time, calls, average per
// call), with the --profile argument that starts from each entry.
// ---------------------------------------------------------------------------------------------
namespace CatEngine {

using FloatingPointMicroseconds = std::chrono::duration<double, std::micro>;

enum class ProfilePhase { Startup = 0, Runtime, Shutdown, Count };

struct ProfileResult {
  const char *Name;
  FloatingPointMicroseconds Start;
  std::chrono::microseconds ElapsedTime;
  std::thread::id ThreadID;
  int Depth = 0; // below the phase or the call it was recorded from
};

// One CE_PROFILE_* call site: whether its name matches the --profile call, worked out once.
struct ProfileSite {
  explicit ProfileSite(const char *name) : Name(name) {}
  const char *Name;
  std::atomic<uint32_t> Generation{0};
  std::atomic<bool> Matches{false};
};

class Instrumentor {
public:
  Instrumentor(const Instrumentor &) = delete;
  Instrumentor(Instrumentor &&) = delete;

  // Never destroyed: every function is profiled, destructors of statics included, and those can
  // run after a function-local static would be gone. (Sessions are ended by the entry point.)
  static Instrumentor &Get() {
    static Instrumentor *instance = new Instrumentor();
    return *instance;
  }

  // Reads the --profile* arguments; returns the others (argv[0] first) for the application.
  // The returned pointers point into argv.
  std::vector<char *> Configure(int argc, char **argv);

  // A phase's session (only opened if that phase is being profiled).
  void BeginSession(ProfilePhase phase, const std::string &filepath);
  void EndSession();
  // Once per main loop iteration (update phase: --profile-frames).
  void OnFrame();

  bool IsRecording() const { return m_Recording.load(std::memory_order_relaxed); }
  bool HasCall() const { return m_HasCall; }
  int GetMaxDepth() const { return m_MaxDepth; }
  bool Matches(ProfileSite &site);
  void WriteProfile(const ProfileResult &result);

  // "void CatEngine::Scene::OnUpdate(CatEngine::Time)" -> "CatEngine::Scene::OnUpdate"
  static std::string QualifiedName(const char *name);
  // Whether a scope's name is the --profile call ("OnUpdate", or "Scene::OnUpdate").
  static bool NameMatches(const char *name, const std::string &call);

private:
  Instrumentor() = default;
  ~Instrumentor() { EndSession(); }

  void InternalEndSession(); // m_Mutex held
  void LogSummary();         // m_Mutex held

  struct PhaseConfig {
    bool Enabled = false;
    std::string Call; // empty: from the phase's top
  };
  struct Stat {
    uint64_t Count = 0;
    double TotalUs = 0.0;
    int Depth = 0;
  };

  std::mutex m_Mutex;
  std::ofstream m_OutputStream;
  bool m_SessionOpen = false;
  ProfilePhase m_Phase = ProfilePhase::Startup;
  std::atomic<bool> m_Recording{false};

  PhaseConfig m_Phases[(int)ProfilePhase::Count];
  bool m_HasCall = false;
  std::string m_Call;
  std::atomic<uint32_t> m_Generation{1};
  int m_MaxDepth = 2;
  int m_MaxFrames = 0; // update: 0 = no limit
  int m_Frames = 0;

  std::unordered_map<const char *, Stat> m_Stats; // this session's, by call site name
};

// Per thread: how deep in profiled scopes, and the depth of the nearest one matching the call.
struct ProfileThreadState {
  int Depth = 0;
  int MatchDepth = -1;
};
inline thread_local ProfileThreadState t_ProfileThread;

class InstrumentationTimer {
public:
  explicit InstrumentationTimer(ProfileSite &site) : m_Site(site) {
    Instrumentor &instrumentor = Instrumentor::Get();
    if (!instrumentor.IsRecording())
      return; // not tracked at all: costs nothing more
    m_Tracked = true;
    ProfileThreadState &thread = t_ProfileThread;
    m_PrevMatchDepth = thread.MatchDepth;
    m_Depth = thread.Depth++;
    if (instrumentor.HasCall() && instrumentor.Matches(site))
      thread.MatchDepth = m_Depth;
    const int base = instrumentor.HasCall() ? thread.MatchDepth : 0;
    m_Relative = m_Depth - base;
    m_Record = base >= 0 && m_Relative <= instrumentor.GetMaxDepth();
    if (m_Record)
      m_StartTimepoint = std::chrono::steady_clock::now();
  }

  ~InstrumentationTimer() {
    if (!m_Tracked)
      return;
    ProfileThreadState &thread = t_ProfileThread;
    thread.Depth = m_Depth;
    thread.MatchDepth = m_PrevMatchDepth;
    if (m_Record)
      Stop();
  }

  InstrumentationTimer(const InstrumentationTimer &) = delete;
  InstrumentationTimer &operator=(const InstrumentationTimer &) = delete;

private:
  void Stop() {
    const auto end = std::chrono::steady_clock::now();
    const auto start = FloatingPointMicroseconds{m_StartTimepoint.time_since_epoch()};
    const auto elapsed = std::chrono::time_point_cast<std::chrono::microseconds>(end).time_since_epoch() -
                         std::chrono::time_point_cast<std::chrono::microseconds>(m_StartTimepoint).time_since_epoch();
    Instrumentor::Get().WriteProfile({m_Site.Name, start, elapsed, std::this_thread::get_id(), m_Relative});
  }

  ProfileSite &m_Site;
  std::chrono::time_point<std::chrono::steady_clock> m_StartTimepoint;
  bool m_Tracked = false, m_Record = false;
  int m_Depth = 0, m_PrevMatchDepth = -1, m_Relative = 0;
};

namespace InstrumentorUtils {

template <size_t N> struct ChangeResult {
  char Data[N];
};

template <size_t N, size_t K>
constexpr auto CleanupOutputString(const char (&expr)[N], const char (&remove)[K]) {
  ChangeResult<N> result = {};

  size_t srcIndex = 0;
  size_t dstIndex = 0;
  while (srcIndex < N) {
    size_t matchIndex = 0;
    while (matchIndex < K - 1 && srcIndex + matchIndex < N - 1 && expr[srcIndex + matchIndex] == remove[matchIndex])
      matchIndex++;
    if (matchIndex == K - 1)
      srcIndex += matchIndex;
    result.Data[dstIndex++] = expr[srcIndex] == '"' ? '\'' : expr[srcIndex];
    srcIndex++;
  }
  return result;
}
} // namespace InstrumentorUtils
} // namespace CatEngine

#ifdef CE_PROFILE
// Resolve which function signature macro will be used. Note that this only
// is resolved when the (pre)compiler starts, so the syntax highlighting
// could mark the wrong one in your editor!
#if defined(__GNUC__) || (defined(__MWERKS__) && (__MWERKS__ >= 0x3000)) || (defined(__ICC) && (__ICC >= 600)) ||    \
    defined(__ghs__)
#define CE_FUNC_SIG __PRETTY_FUNCTION__
#elif defined(__DMC__) && (__DMC__ >= 0x810)
#define CE_FUNC_SIG __PRETTY_FUNCTION__
#elif (defined(__FUNCSIG__) || (_MSC_VER))
#define CE_FUNC_SIG __FUNCSIG__
#elif (defined(__INTEL_COMPILER) && (__INTEL_COMPILER >= 600)) || (defined(__IBMCPP__) && (__IBMCPP__ >= 500))
#define CE_FUNC_SIG __FUNCTION__
#elif defined(__BORLANDC__) && (__BORLANDC__ >= 0x550)
#define CE_FUNC_SIG __FUNC__
#elif defined(__STDC_VERSION__) && (__STDC_VERSION__ >= 199901)
#define CE_FUNC_SIG __func__
#elif defined(__cplusplus) && (__cplusplus >= 201103)
#define CE_FUNC_SIG __func__
#else
#define CE_FUNC_SIG "CE_FUNC_SIG unknown!"
#endif

#define CE_PROFILE_CONFIGURE(argc, argv) ::CatEngine::Instrumentor::Get().Configure(argc, argv)
#define CE_PROFILE_BEGIN_SESSION(phase, filepath) ::CatEngine::Instrumentor::Get().BeginSession(phase, filepath)
#define CE_PROFILE_END_SESSION() ::CatEngine::Instrumentor::Get().EndSession()
#define CE_PROFILE_FRAME() ::CatEngine::Instrumentor::Get().OnFrame()
#define CE_PROFILE_SCOPE_LINE2(name, line)                                                                             \
  static constexpr auto fixedName##line = ::CatEngine::InstrumentorUtils::CleanupOutputString(name, "__cdecl ");     \
  static ::CatEngine::ProfileSite profileSite##line(fixedName##line.Data);                                             \
  ::CatEngine::InstrumentationTimer timer##line(profileSite##line)
#define CE_PROFILE_SCOPE_LINE(name, line) CE_PROFILE_SCOPE_LINE2(name, line)
#define CE_PROFILE_SCOPE(name) CE_PROFILE_SCOPE_LINE(name, __LINE__)
#define CE_PROFILE_FUNCTION() CE_PROFILE_SCOPE(CE_FUNC_SIG)
#else
#define CE_PROFILE_CONFIGURE(argc, argv) std::vector<char *>(argv, argv + argc)
#define CE_PROFILE_BEGIN_SESSION(phase, filepath)
#define CE_PROFILE_END_SESSION()
#define CE_PROFILE_FRAME()
#define CE_PROFILE_SCOPE(name)
#define CE_PROFILE_FUNCTION()
#endif
