#include "cepch.h" // IWYU pragma: keep

#include "Instrumentor.h"

#include <iomanip>
#include <sstream>

namespace CatEngine {

namespace {

constexpr int kDefaultFrames = 300; // update, with no --profile: a sample, not the whole run
const char *kPhaseNames[] = {"start", "update", "shutdown"};

bool ParsePhase(std::string word, ProfilePhase &out) {
  for (char &c : word)
    c = (char)std::tolower((unsigned char)c);
  if (word == "start" || word == "startup")
    out = ProfilePhase::Startup;
  else if (word == "update" || word == "runtime" || word == "run")
    out = ProfilePhase::Runtime;
  else if (word == "shutdown" || word == "stop")
    out = ProfilePhase::Shutdown;
  else
    return false;
  return true;
}

void Report(const std::string &message, bool error = false) {
  if (Log::GetAPILogger()) {
    if (error)
      CE_API_ERROR("{}", message);
    else
      CE_API_INFO("{}", message);
  } else {
    (error ? std::cerr : std::cout) << message << "\n";
  }
}

} // namespace

// ---- Names ---------------------------------------------------------------------------------

std::string Instrumentor::QualifiedName(const char *name) {
  // A signature: the part before its parameter list, without the return type. Template
  // arguments are dropped ("Foo<int>::Bar" -> "Foo::Bar"), so they never need to be typed.
  const std::string_view s(name);
  int depth = 0;
  size_t open = std::string_view::npos, start = 0;
  for (size_t i = 0; i < s.size(); ++i) {
    const char c = s[i];
    if (c == '<')
      ++depth;
    else if (c == '>' && depth > 0)
      --depth;
    else if (depth == 0 && c == ' ')
      start = i + 1; // past the return type ("void ", "static void ")
    else if (depth == 0 && c == '(') {
      open = i;
      break;
    }
  }
  if (open == std::string_view::npos) // a CE_PROFILE_SCOPE("label"): the label
    return std::string(s);
  std::string out;
  depth = 0;
  for (size_t i = start; i < open; ++i) {
    if (s[i] == '<')
      ++depth;
    else if (s[i] == '>' && depth > 0)
      --depth;
    else if (depth == 0)
      out += s[i];
  }
  return out;
}

bool Instrumentor::NameMatches(const char *name, const std::string &call) {
  if (call.empty())
    return false;
  if (call == name)
    return true;
  const std::string qualified = QualifiedName(name);
  if (qualified == call)
    return true;
  // "OnUpdate" matches "...::OnUpdate"; "Scene::OnUpdate" matches "...::Scene::OnUpdate".
  return qualified.size() > call.size() + 2 && qualified.ends_with(call) &&
         qualified.compare(qualified.size() - call.size() - 2, 2, "::") == 0;
}

bool Instrumentor::Matches(ProfileSite &site) {
  const uint32_t generation = m_Generation.load(std::memory_order_relaxed);
  if (site.Generation.load(std::memory_order_acquire) != generation) {
    site.Matches.store(NameMatches(site.Name, m_Call), std::memory_order_relaxed);
    site.Generation.store(generation, std::memory_order_release);
  }
  return site.Matches.load(std::memory_order_relaxed);
}

// ---- Configuration ---------------------------------------------------------------------------

std::vector<char *> Instrumentor::Configure(int argc, char **argv) {
  std::vector<char *> rest;
  if (argc > 0)
    rest.push_back(argv[0]);
  bool anyProfile = false, framesGiven = false;
  for (PhaseConfig &p : m_Phases) // (from the defaults, every time)
    p = {};
  m_MaxDepth = 2;
  m_MaxFrames = 0;

  auto value = [&](int &i, const std::string &flag, std::string &out) {
    const std::string arg = argv[i];
    if (arg.starts_with(flag + "=")) {
      out = arg.substr(flag.size() + 1);
      return true;
    }
    if (arg == flag) {
      if (i + 1 < argc) {
        out = argv[++i];
        return true;
      }
      Report("Profiler: " + flag + " needs a value", true);
    }
    return false;
  };

  for (int i = 1; i < argc; ++i) {
    std::string v;
    if (value(i, "--profile-depth", v)) {
      m_MaxDepth = std::max(0, std::atoi(v.c_str()));
    } else if (value(i, "--profile-frames", v)) {
      m_MaxFrames = std::max(0, std::atoi(v.c_str()));
      framesGiven = true;
    } else if (value(i, "--profile", v)) {
      anyProfile = true;
      if (v == "none" || v == "off")
        continue;
      if (v == "all") {
        for (PhaseConfig &p : m_Phases)
          p.Enabled = true;
        continue;
      }
      const size_t slash = v.find('/');
      ProfilePhase phase;
      if (!ParsePhase(v.substr(0, slash), phase)) {
        Report("Profiler: '" + v + "' isn't start, update or shutdown (then /Call or /Class::Call)", true);
        continue;
      }
      PhaseConfig &p = m_Phases[(int)phase];
      p.Enabled = true;
      p.Call = slash == std::string::npos ? "" : v.substr(slash + 1);
    } else if (std::string(argv[i]) == "--profile-depth" || std::string(argv[i]) == "--profile-frames") {
      // (missing value: reported above)
    } else {
      rest.push_back(argv[i]);
    }
  }

  if (!anyProfile) { // the default: every phase, shallow, a sample of the update
    for (PhaseConfig &p : m_Phases)
      p.Enabled = true;
    if (!framesGiven)
      m_MaxFrames = kDefaultFrames;
  }

  std::string summary;
  for (int p = 0; p < (int)ProfilePhase::Count; ++p)
    if (m_Phases[p].Enabled)
      summary += std::string(summary.empty() ? "" : ", ") + kPhaseNames[p] +
                 (m_Phases[p].Call.empty() ? "" : "/" + m_Phases[p].Call);
  if (anyProfile || framesGiven)
    Report("Profiler: " + (summary.empty() ? std::string("off") : summary) + " (" + std::to_string(m_MaxDepth) +
           " level" + (m_MaxDepth == 1 ? "" : "s") + " deep" +
           (m_MaxFrames > 0 ? ", " + std::to_string(m_MaxFrames) + " frames" : "") + ")");
  return rest;
}

// ---- Sessions --------------------------------------------------------------------------------

void Instrumentor::BeginSession(ProfilePhase phase, const std::string &filepath) {
  std::lock_guard lock(m_Mutex);
  if (m_SessionOpen)
    InternalEndSession();
  const PhaseConfig &config = m_Phases[(int)phase];
  m_Phase = phase;
  m_Frames = 0;
  m_Stats.clear();
  if (!config.Enabled)
    return; // (that phase's earlier file stays as it was)

  m_OutputStream.open(filepath);
  if (!m_OutputStream.is_open()) {
    Report("Profiler couldn't open '" + filepath + "'", true);
    return;
  }
  m_Call = config.Call;
  m_HasCall = !m_Call.empty();
  m_Generation.fetch_add(1); // call sites re-check their names against this call
  m_OutputStream << "{\"otherData\": {},\"traceEvents\":[{}";
  m_SessionOpen = true;
  m_Recording = true;
}

void Instrumentor::EndSession() {
  std::lock_guard lock(m_Mutex);
  InternalEndSession();
}

void Instrumentor::InternalEndSession() {
  m_Recording = false;
  if (!m_SessionOpen)
    return;
  m_OutputStream << "]}";
  m_OutputStream.close();
  m_SessionOpen = false;
  LogSummary();
}

void Instrumentor::OnFrame() {
  if (m_Phase != ProfilePhase::Runtime || !m_Recording || m_MaxFrames <= 0)
    return;
  if (++m_Frames < m_MaxFrames)
    return;
  std::lock_guard lock(m_Mutex);
  Report("Profiler: recorded " + std::to_string(m_Frames) + " frames of the update (--profile-frames to change)");
  InternalEndSession();
}

void Instrumentor::WriteProfile(const ProfileResult &result) {
  std::lock_guard lock(m_Mutex);
  if (!m_SessionOpen)
    return;
  m_OutputStream << std::setprecision(3) << std::fixed;
  m_OutputStream << ",{\"cat\":\"function\",\"dur\":" << result.ElapsedTime.count() << ",\"name\":\"" << result.Name
                 << "\",\"ph\":\"X\",\"pid\":0,\"tid\":" << result.ThreadID << ",\"ts\":" << result.Start.count()
                 << "}";
  Stat &stat = m_Stats[result.Name];
  ++stat.Count;
  stat.TotalUs += (double)result.ElapsedTime.count();
  stat.Depth = result.Depth;
}

void Instrumentor::LogSummary() {
  if (m_Stats.empty())
    return;
  // The slowest first, as qualified names, with the argument to drill into each.
  struct Row {
    std::string Name;
    Stat S;
  };
  std::vector<Row> rows;
  std::unordered_map<std::string, size_t> byName; // sites with the same qualified name combine
  for (const auto &[site, stat] : m_Stats) {
    const std::string name = QualifiedName(site);
    auto [it, added] = byName.try_emplace(name, rows.size());
    if (added) {
      rows.push_back({name, stat});
    } else {
      Stat &s = rows[it->second].S;
      s.Count += stat.Count;
      s.TotalUs += stat.TotalUs;
      s.Depth = std::min(s.Depth, stat.Depth);
    }
  }
  std::sort(rows.begin(), rows.end(), [](const Row &a, const Row &b) { return a.S.TotalUs > b.S.TotalUs; });

  const char *phase = kPhaseNames[(int)m_Phase];
  std::ostringstream out;
  out << "Profiler summary: " << phase << (m_HasCall ? "/" + m_Call : "") << " (slowest first)\n";
  out << std::fixed << std::setprecision(2);
  constexpr size_t kRows = 20;
  for (size_t i = 0; i < rows.size() && i < kRows; ++i) {
    const Row &r = rows[i];
    // The shortest name that's still specific: Class::Call.
    std::string drill = r.Name;
    if (const size_t last = drill.rfind("::"); last != std::string::npos)
      if (const size_t prev = drill.rfind("::", last - 1); prev != std::string::npos)
        drill = drill.substr(prev + 2);
    out << "  " << std::string(std::min(r.S.Depth, 8) * 2, ' ') << r.Name << "  " << r.S.TotalUs / 1000.0 << " ms total, "
        << r.S.Count << (r.S.Count == 1 ? " call" : " calls") << ", " << r.S.TotalUs / 1000.0 / (double)r.S.Count
        << " ms avg   [--profile " << phase << "/" << drill << "]\n";
  }
  if (rows.size() > kRows)
    out << "  (" << rows.size() - kRows << " more in the trace file)";
  Report(out.str());
}

} // namespace CatEngine
