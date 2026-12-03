#include "cepch.h" // IWYU pragma: keep

#include "ScriptEngine.h"
#include "CatEngine/Packages/PackageManager.h"
#include "CatEngine/Renderer/ExternalRendering.h"
#include "CatEngine/Physics/Physics.h"

#include "ScriptGlue.h"
#include "EditorScripting.h"

#include "CatEngine/Core/Application.h"
#include "CatEngine/Core/Hash.h"
#include "CatEngine/Core/LoadingScreen.h"
#include "CatEngine/Editor/PanelManager.h"
#include "CatEngine/Editor/Panels/ConsolePanel.h"
#include "CatEngine/Scripting/ScriptConsole.h"
#include "CatEngine/Project/Project.h"

#include <Capybara/Core/Capybara.h>
#include <Capybara/JIT/JIT.h>

#include <cxxabi.h>
#include <dlfcn.h>

namespace CatEngine {
static std::unordered_map<std::string, DataType> s_DataTypeLookup = {
    {"short", DataType::Short},
    {"int16_t", DataType::Short},
    {"unsigned short", DataType::UShort},
    {"uint16_t", DataType::UShort},
    {"int", DataType::Int},
    {"int32_t", DataType::Int},
    {"unsigned int", DataType::UInt},
    {"uint32_t", DataType::UInt},
    {"long", DataType::Long},
    {"int64_t", DataType::Long},
    {"unsigned long", DataType::ULong},
    {"uint64_t", DataType::ULong},

    {"float", DataType::Float},
    {"double", DataType::Double},

    {"bool", DataType::Bool},

    {"Vector2", DataType::Vector2},
    {"Vector3", DataType::Vector3},
    {"Vector4", DataType::Vector4},

    {"vector", DataType::DynamicVector},

    {"Object", DataType::Entity},

    {"Texture", DataType::Texture2D},
    {"Prefab", DataType::Prefab},
    {"AudioClip", DataType::AudioClip},
    {"AnimationClip", DataType::AnimationClip},
    {"AnimatorController", DataType::AnimatorController},

    {"string", DataType::String},
    {"std::string", DataType::String},

#define CE_SCRIPT_COMPONENT_LOOKUP(Name, Component) {#Name, DataType::Name},
    CE_SCRIPT_COMPONENT_TYPES(CE_SCRIPT_COMPONENT_LOOKUP)
#undef CE_SCRIPT_COMPONENT_LOOKUP
};

struct ScriptEngineData {
  std::filesystem::path CoreLibraryPath;

  std::unordered_map<UUID, Ref<ScriptClass>> EntityClasses;
  std::unordered_map<UUID, EntityScriptInstanceMap> EntityInstances;
  std::unordered_map<UUID, ScriptFieldMap> EntityScriptFields;

  // Edit mode: script objects for the editor's script API, by entity then script.
  std::unordered_map<UUID, std::unordered_map<uint64_t, Ref<ScriptInstance>>> EditorInstances;
  std::unordered_map<std::string, std::vector<ScriptEngine::ContextMenuAction>> ContextMenus; // by class

  Ref<Scene> SceneContext = nullptr;
};

static ScriptEngineData *s_ScriptData = nullptr;

////////////////////////////////////////////////////////////////////////////
// Script Engine ///////////////////////////////////////////////////////////
////////////////////////////////////////////////////////////////////////////

ScriptEngine::ScriptEngine() {
  CE_PROFILE_FUNCTION();
  if (s_Instance) {
    return;
  }
  s_Instance = this;

  s_ScriptData = new ScriptEngineData();
}

void ScriptEngine::Init() {
  CE_PROFILE_FUNCTION();
  ScriptGlue::RegisterComponents();
  ScriptGlue::RegisterFunctions();

  CapyInit();

  LoadBinaryClasses(/*reloadLibrary*/ true); // CapyInit just loaded it
}

std::filesystem::path ScriptEngine::ScriptCoreLibrary() {
#ifdef CE_SCRIPTCORE_BUILD_DIR
  // (this build's own; it moved or wasn't made: the engine tree's usual one)
  const std::filesystem::path own = std::filesystem::path(CE_SCRIPTCORE_BUILD_DIR) / "libCatScriptCore.so";
  std::error_code ec;
  if (std::filesystem::exists(own, ec))
    return own;
#endif
  return Application::Get().GetMainPath() / "build/CatScriptCore/libCatScriptCore.so";
}

size_t ScriptEngine::PlanLoadWork() {
  CE_PROFILE_FUNCTION();
  if (IsPrebuilt())
    return 0; // (nothing to compile)
  Capybara::Jit::SetBuildDirectory(Project::GetAssetDirectory() / ".capy");
  Capybara::Capybara::SetExternalLibrary(ScriptEngine::ScriptCoreLibrary(), Application::Get().GetMainPath() / "CatScriptCore/src");
  Capybara::Capybara::SetExtraIncludeDirectories({Application::Get().GetMainPath() / "CatPhysics/include"});
  Capybara::Jit::SetSourcePath(Project::GetAssetDirectory());
  PackageManager::ApplyScriptBuildFlags(); // (the system libraries installed packages' scripts use)
  if (!Capybara::Jit::HasSourceFiles())
    return 0;
  bool willLink = false;
  const int compile = Capybara::Jit::CountOutdated(&willLink);
  return (size_t)compile + (willLink ? 1 : 0) + 1; // + reading the script types
}

void ScriptEngine::Shutdown() {
  CE_PROFILE_FUNCTION();
  s_ScriptData->EntityInstances.clear(); // before Capybara goes away
  s_ScriptData->EntityScriptFields.clear();
  s_ScriptData->EntityClasses.clear();
  delete s_ScriptData;
  s_ScriptData = nullptr;
  CapyShutdown();
}

void ScriptEngine::SetSceneContext(Ref<Scene> scene) {
  CE_PROFILE_FUNCTION();
  s_ScriptData->SceneContext = scene;
}

void ScriptEngine::OnRuntimeStop() {
  CE_PROFILE_FUNCTION();
  // Every script hears that it's going (play stopping, the scene changing), while its object and
  // the scene still exist: the place to let go of what it holds outside the engine. The GPU work
  // already recorded is run first: it may write into images those scripts are about to give back.
  ExternalRendering::FinishGPUWork();
  for (auto &[entity, scripts] : s_ScriptData->EntityInstances)
    for (auto &[scriptID, script] : scripts)
      if (script)
        script->Invoke("OnDestroy");
  s_ScriptData->EntityInstances.clear();
  s_ScriptData->SceneContext = nullptr;
}

// ---- Script compile errors in the console ------------------------------------------------
// Capybara reports each compiler/linker message as it compiles; they're collected here and
// written to the console on the main thread as  File.cpp:LINE (message).
namespace {
std::mutex s_DiagnosticMutex;
std::vector<Capybara::CompileDiagnostic> s_PendingDiagnostics;
bool s_LastCompileFailed = false;

// Capybara's progress steps. On the main thread (reading the types after loading) they go to
// the loading screen directly; from the compile worker they're queued for the main thread
// (the loading screen draws with OpenGL) and kept as the status bar's text.
std::thread::id s_MainThread;
std::mutex s_ProgressMutex;
std::vector<std::string> s_PendingSteps;
std::string s_CompileStatus;

void ReportProgress(const std::string &step) {
  CE_PROFILE_FUNCTION();
  if (std::this_thread::get_id() == s_MainThread) {
    LoadingScreen::Step(step);
    return;
  }
  std::scoped_lock lock(s_ProgressMutex);
  s_PendingSteps.push_back(step);
  s_CompileStatus = step;
}

// Main thread: the steps the worker reported, to the loading screen.
void FlushProgress() {
  CE_PROFILE_FUNCTION();
  std::vector<std::string> steps;
  {
    std::scoped_lock lock(s_ProgressMutex);
    steps.swap(s_PendingSteps);
  }
  for (const std::string &step : steps)
    LoadingScreen::Step(step);
}

void CollectDiagnostic(const Capybara::CompileDiagnostic &d) {
  CE_PROFILE_FUNCTION();
  std::scoped_lock lock(s_DiagnosticMutex);
  s_PendingDiagnostics.push_back(d);
}

std::string FormatDiagnostic(const Capybara::CompileDiagnostic &d) {
  CE_PROFILE_FUNCTION();
  std::string where = d.File.empty() ? std::string("Linker") : d.File.filename().string();
  if (d.Line > 0)
    where += ":" + std::to_string(d.Line);
  return where + " (" + d.Message + ")";
}

// Writes what's been collected; with `finished`, also how the compile went.
void FlushDiagnostics(bool finished, bool succeeded) {
  CE_PROFILE_FUNCTION();
  std::vector<Capybara::CompileDiagnostic> diagnostics;
  {
    std::scoped_lock lock(s_DiagnosticMutex);
    diagnostics.swap(s_PendingDiagnostics);
  }
  int errors = 0;
  for (const auto &d : diagnostics)
    errors += d.Level == Capybara::CompileDiagnostic::Severity::Error;
  if (diagnostics.empty() && !(finished && s_LastCompileFailed && succeeded))
    return;

  Application::Get().SubmitToMainThread([diagnostics, errors, finished, succeeded]() {
    PanelManager *panels = PanelManager::TryGet(); // (the runtime has none: the log gets them)
    auto console = panels ? panels->GetPanel<ConsolePanel>("ConsolePanel") : nullptr;
    if (!console) {
      for (const auto &d : diagnostics)
        ScriptConsole::Write(d.Level == Capybara::CompileDiagnostic::Severity::Error ? ScriptConsole::Level::Error
                                                                                    : ScriptConsole::Level::Warning,
                             FormatDiagnostic(d));
      return;
    }
    for (const auto &d : diagnostics) {
      if (d.Level == Capybara::CompileDiagnostic::Severity::Error)
        console->WriteError(FormatDiagnostic(d));
      else
        console->WriteWarning(FormatDiagnostic(d));
    }
    if (!finished)
      return;
    if (errors > 0) {
      console->WriteError("Script compilation failed with " + std::to_string(errors) + " error" +
                          (errors == 1 ? "" : "s") + "; the last working scripts are still loaded");
      s_LastCompileFailed = true;
    } else if (succeeded && s_LastCompileFailed) {
      console->WriteLog("Scripts compiled successfully");
      s_LastCompileFailed = false;
    }
  });
}
} // namespace

bool ScriptEngine::IsCompiling() { CE_PROFILE_FUNCTION(); return Capybara::Jit::IsCompiling(); }

std::string ScriptEngine::GetCompileStatus() {
  CE_PROFILE_FUNCTION();
  std::scoped_lock lock(s_ProgressMutex);
  return s_CompileStatus;
}

void ScriptEngine::PollJIT() {
  CE_PROFILE_FUNCTION();
  if (!s_ScriptData->SceneContext || s_ScriptData->SceneContext->IsRunning())
    return; // (a compile still runs; its library loads when back in edit mode)

  bool reloaded = false;
  const auto state = Capybara::Jit::PollAsync(&reloaded);
  {
    std::scoped_lock lock(s_ProgressMutex);
    s_PendingSteps.clear(); // (only the loading screen wants these)
  }
  if (state == Capybara::Jit::CompileState::Compiling) {
    FlushDiagnostics(/*finished*/ false, false); // errors show as they come
    return;
  }
  if (state != Capybara::Jit::CompileState::Finished)
    return;
  {
    std::scoped_lock lock(s_ProgressMutex);
    s_CompileStatus.clear();
  }
  FlushDiagnostics(/*finished*/ true, reloaded);
  if (!reloaded)
    return;

  Application::Get().SubmitToMainThread([this]() {
    LoadBinaryClasses();

    ScriptGlue::RegisterFunctions();
    ScriptGlue::RegisterComponents();
  });
}

bool ScriptEngine::ScriptClassExists(const std::string_view &className) {
  CE_PROFILE_FUNCTION();
  // TODO: Crossover event! Add namespace tracking, i.e anything before the
  // class name
  uint64_t hash = Hash::GenerateFNVHash(className.data());
  return s_ScriptData->EntityClasses.find(hash) !=
         s_ScriptData->EntityClasses.end();
}

std::vector<Ref<ScriptInstance>> ScriptEngine::GetActiveScriptInstances(Entity entity, bool requireLoaded) {
  CE_PROFILE_FUNCTION();
  std::vector<Ref<ScriptInstance>> out;
  if (!entity || !entity.HasComponent<ScriptComponentContainer>() ||
      !entity.HasComponent<ObjectStateComponent>())
    return out;
  if (!entity.GetComponent<ObjectStateComponent>().Active)
    return out;

  auto it = s_ScriptData->EntityInstances.find(entity.GetUUID());
  if (it == s_ScriptData->EntityInstances.end())
    return out;

  for (auto &sc : entity.GetComponent<ScriptComponentContainer>().Scripts) {
    if (!sc.Active || (requireLoaded && !sc.Loaded))
      continue;
    auto inst = it->second.find(sc.ScriptID);
    if (inst != it->second.end() && inst->second)
      out.push_back(inst->second); // copies the refs, so handlers can't invalidate iteration
  }
  return out;
}

Ref<ScriptInstance> ScriptEngine::FindScript(Entity entity, std::string_view className) {
  CE_PROFILE_FUNCTION();
  for (auto &s : GetActiveScriptInstances(entity))
    if (s->m_ScriptClass->m_ClassName == className) return s;
  return nullptr;
}

bool ScriptEngine::DispatchUIEvent(Entity target, const UIEvent &ev) {
  CE_PROFILE_FUNCTION();
  const uint32_t bit = 1u << (uint32_t)ev.Type;
  bool consumed = false;
  for (auto &s : GetActiveScriptInstances(target, true)) {
    if (!(s->m_ScriptClass->m_UIHandlerBits & bit))
      continue;
    consumed |= s->InvokeUIEvent(ev);
  }
  return consumed;
}

// The full demangled name of a method ("CatEngine::PlayerController::ApplyHealth(float const&)").
// Capybara keeps only the bare name, but every method keeps its resolved address, and dladdr
// maps that back to the mangled symbol.
static std::string DemangledSymbol(void *symbol) {
  CE_PROFILE_FUNCTION();
  Dl_info info{};
  if (!symbol || !dladdr(symbol, &info) || !info.dli_sname)
    return {};
  int status = 0;
  char *demangled = abi::__cxa_demangle(info.dli_sname, nullptr, nullptr, &status);
  if (status != 0 || !demangled)
    return {};
  std::string full = demangled;
  std::free(demangled);
  return full;
}

// Splits "A::B::Owner::Method(params) const" into the owner class and "(params)".
static bool SplitSignature(const std::string &full, std::string &owner, std::string &params) {
  CE_PROFILE_FUNCTION();
  const size_t open = full.find('(');
  const size_t close = full.rfind(')');
  if (open == std::string::npos || close == std::string::npos || close < open)
    return false;
  params = full.substr(open, close - open + 1);
  const std::string scoped = full.substr(0, open);     // "A::B::Owner::Method"
  const size_t methodSep = scoped.rfind("::");
  if (methodSep == std::string::npos)
    return false;
  const std::string scope = scoped.substr(0, methodSep); // "A::B::Owner"
  const size_t ownerSep = scope.rfind("::");
  owner = ownerSep == std::string::npos ? scope : scope.substr(ownerSep + 2);
  return true;
}

// The parameter shapes an event call can marshal: nothing, or one bool/int/float by value or by
// const&, or one std::string by const&. A const& is passed as the address of the value.
static bool ParseUIArgument(const std::string &params, UIArgType &out, bool &byRef) {
  CE_PROFILE_FUNCTION();
  byRef = false;
  if (params == "()" || params == "(void)") { out = UIArgType::None; return true; }
  if (params == "(bool)")  { out = UIArgType::Bool; return true; }
  if (params == "(int)")   { out = UIArgType::Int; return true; }
  if (params == "(float)") { out = UIArgType::Float; return true; }
  byRef = true;
  if (params == "(bool const&)")  { out = UIArgType::Bool; return true; }
  if (params == "(int const&)")   { out = UIArgType::Int; return true; }
  if (params == "(float const&)") { out = UIArgType::Float; return true; }

  // libstdc++ spells std::string as
  // "std::__cxx11::basic_string<char, std::char_traits<char>, std::allocator<char> > const&",
  // so only commas outside template brackets separate parameters.
  int depth = 0;
  for (char c : params) {
    if (c == '<') ++depth;
    else if (c == '>') --depth;
    else if (c == ',' && depth == 0) return false; // more than one parameter
  }
  if (params.find("basic_string<char") != std::string::npos &&
      (params.ends_with("const&)") || params.ends_with("const &)"))) {
    out = UIArgType::String;
    return true;
  }
  return false;
}

// Every class/struct name declared in CatScriptCore's headers, macro bodies included (that is
// where the *Proxy helpers are spelled out).
static std::unordered_set<std::string> CollectEngineTypeNames(const std::filesystem::path &includeDir) {
  CE_PROFILE_FUNCTION();
  std::unordered_set<std::string> names;
  static const std::regex decl(R"(\b(?:class|struct)\s+(?:__attribute__\s*\(\(.*?\)\)\s*)?([A-Za-z_]\w*))");
  std::error_code ec;
  for (const auto &entry : std::filesystem::recursive_directory_iterator(includeDir, ec)) {
    const auto ext = entry.path().extension();
    if (!entry.is_regular_file() || (ext != ".h" && ext != ".hpp"))
      continue;
    std::ifstream in(entry.path());
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    // Declarations only: a class named in a comment (a usage example, say) isn't one of these,
    // and taking it for one would hide a script of that name from the editor.
    static const std::regex comments(R"(//[^\n]*|/\*[\s\S]*?\*/)");
    text = std::regex_replace(text, comments, " ");
    for (auto it = std::sregex_iterator(text.begin(), text.end(), decl); it != std::sregex_iterator(); ++it)
      names.insert((*it)[1].str());
  }
  return names;
}

std::vector<UICallableMethod> ScriptEngine::GetUICallableMethods(const std::string &className) {
  CE_PROFILE_FUNCTION();
  if (auto cached = m_CallableMethodCache.find(className); cached != m_CallableMethodCache.end())
    return cached->second;

  std::vector<UICallableMethod> out;
  Ref<ScriptClass> cls = GetScriptClass(className.c_str());
  if (!cls || !cls->m_ClassObject)
    return out; // not cached: the class may just not be loaded yet

  // Engine callbacks are driven by the engine, not by events.
  static const std::unordered_set<std::string> kReserved = {
      "OnCreate", "OnStart", "Start", "OnUpdate", "Update", "OnFixedUpdate", "OnDestroy",
      "OnCollisionEnter", "OnCollisionExit", "OnTriggerEnter", "OnTriggerExit"};

  std::unordered_set<std::string> seen;
  for (const auto &method : cls->m_ClassObject->Methods) {
    if (method.Visibility == Capybara::MemberVisibility::Private ||
        method.Visibility == Capybara::MemberVisibility::Protected)
      continue;
    // Capybara invokes the first method with a name, so overloads after it can't be reached.
    if (!seen.insert(method.Name).second || kReserved.contains(method.Name) || method.Name.starts_with("operator"))
      continue;
    bool isHandler = false;
    for (const auto &h : kUIHandlers)
      isHandler |= method.Name == h.Method;
    if (isHandler)
      continue;

    std::string owner, params;
    if (!SplitSignature(DemangledSymbol(method.SymbolPointer), owner, params))
      continue;
    // Inherited from CatScriptCore (Object::tag(), FindObjectByName, proxies...): not the
    // script's own API.
    if (IsEngineScriptType(owner))
      continue;

    UIArgType arg;
    bool byRef;
    if (!ParseUIArgument(params, arg, byRef))
      continue;

    std::string shown;
    switch (arg) {
      case UIArgType::None:   shown = "()"; break;
      case UIArgType::Bool:   shown = byRef ? "(const bool&)" : "(bool)"; break;
      case UIArgType::Int:    shown = byRef ? "(const int&)" : "(int)"; break;
      case UIArgType::Float:  shown = byRef ? "(const float&)" : "(float)"; break;
      case UIArgType::String: shown = "(const std::string&)"; break;
      default: break;
    }
    out.push_back({method.Name, arg, byRef, method.Name + shown});
  }
  std::sort(out.begin(), out.end(), [](const auto &a, const auto &b) { return a.Name < b.Name; });
  m_CallableMethodCache[className] = out;
  return out;
}

std::vector<std::string> ScriptEngine::GetScriptClassNames() {
  CE_PROFILE_FUNCTION();
  std::vector<std::string> out;
  for (auto &[id, cls] : GetScriptClasses())
    if (cls)
      out.push_back(cls->GetClassName());
  std::sort(out.begin(), out.end());
  return out;
}

bool ScriptEngine::InvokeUICall(Entity e, const std::string &className, const std::string &method,
                                const UIArgument &arg) {
  CE_PROFILE_FUNCTION();
  Ref<ScriptInstance> s = FindScript(e, className);
  if (!s || !s->HasMethod(method)) {
    CE_API_WARN("UI event: '{}' has no {} script with a method {}; call skipped", e.GetName(), className, method);
    return false;
  }

  // The saved call must still match the method's real signature; calling with the wrong
  // argument shape would be undefined behaviour.
  const UICallableMethod *sig = nullptr;
  const auto methods = GetUICallableMethods(className);
  for (const auto &m : methods)
    if (m.Name == method)
      sig = &m;
  if (!sig || sig->Argument != arg.Type) {
    CE_API_WARN("UI event: {}.{} doesn't take a {} argument any more; call skipped", className, method,
                (int)arg.Type);
    return false;
  }

  // A const& parameter is passed as the address of the value.
  switch (arg.Type) {
    case UIArgType::None: s->Invoke<void>(method); break;
    case UIArgType::Bool: {
      bool v = arg.Bool;
      if (sig->ByReference) { const bool *p = &v; s->Invoke<void>(method, p); }
      else s->Invoke<void>(method, v);
      break;
    }
    case UIArgType::Int: {
      int v = arg.Int;
      if (sig->ByReference) { const int *p = &v; s->Invoke<void>(method, p); }
      else s->Invoke<void>(method, v);
      break;
    }
    case UIArgType::Float: {
      float v = arg.Float;
      if (sig->ByReference) { const float *p = &v; s->Invoke<void>(method, p); }
      else s->Invoke<void>(method, v);
      break;
    }
    case UIArgType::String: {
      const std::string *p = &arg.String;
      s->Invoke<void>(method, p);
      break;
    }
    default: return false; // vectors/colours aren't script argument types
  }
  return true;
}

bool ScriptEngine::HasUIHandler(Entity e, uint32_t eventBits) {
  CE_PROFILE_FUNCTION();
  auto &ctx = s_ScriptData->SceneContext;
  if (!ctx || !ctx->IsRunning() || !e || !e.HasComponent<ScriptComponentContainer>() ||
      !e.GetComponent<ObjectStateComponent>().Active)
    return false;

  auto it = s_ScriptData->EntityInstances.find(e.GetUUID());
  if (it == s_ScriptData->EntityInstances.end())
    return false;

  for (auto &sc : e.GetComponent<ScriptComponentContainer>().Scripts) {
    if (!sc.Active || !sc.Loaded) continue;
    auto inst = it->second.find(sc.ScriptID);
    if (inst != it->second.end() && inst->second &&
        (inst->second->m_ScriptClass->m_UIHandlerBits & eventBits))
      return true;
  }
  return false;
}

void ScriptEngine::LoadEntityScriptInstances(Entity entity) {
  CE_PROFILE_FUNCTION();
  auto &scc = entity.GetComponent<ScriptComponentContainer>();

  for (auto &sc : scc.Scripts) {
    if (!ScriptEngine::ScriptClassExists(sc.ClassName.c_str()))
        continue;

    UUID entUUID = entity.GetUUID();

    // Create the script instance and register it immediately
    // so global lookups/registries can see that it exists in memory.
    Ref<ScriptInstance> instance = CreateRef<ScriptInstance>(s_ScriptData->EntityClasses[Hash::GenerateFNVHash(sc.ClassName)], entity);

    if (!instance)
      continue;

    s_ScriptData->EntityInstances[entUUID][sc.ScriptID] = instance;
  }
}

void ScriptEngine::LoadEnityFieldInstances(Entity enitity) {
  CE_PROFILE_FUNCTION();
  auto &scc = enitity.GetComponent<ScriptComponentContainer>();
  UUID entUUID = enitity.GetUUID();

  if (s_ScriptData->EntityInstances.find(entUUID) ==
    s_ScriptData->EntityInstances.end())
    return;

  auto &scriptInstances = s_ScriptData->EntityInstances[entUUID];

  for (auto &sc : scc.Scripts) {
    if (scriptInstances.find(sc.ScriptID) == scriptInstances.end())
      continue;

    auto &instance = scriptInstances[sc.ScriptID];

    // Copy saved field values into the instance memory
    if (s_ScriptData->EntityScriptFields.find(entUUID) !=
      s_ScriptData->EntityScriptFields.end()) {
      auto &scriptFieldMap = s_ScriptData->EntityScriptFields.at(entUUID);

      if (scriptFieldMap.find(sc.ScriptID) != scriptFieldMap.end()) {
        auto &fieldMap = scriptFieldMap.at(sc.ScriptID);
        for (auto &[fieldHash, fieldInstance] : fieldMap) {
          if (fieldInstance.Field.IsVector) {
            // Pass the editor's serialized VectorBuffer blob into the
            // instance initializer
            if (fieldInstance.Field.ElementType ==
              DataType::ScriptComponent) {
              // 1. Copy the VectorData object so we don't corrupt
              // s_ScriptData->EntityScriptFields
              auto runtimeVectorData = fieldInstance.VectorData;

              for (size_t i = 0; i < runtimeVectorData.GetCount(); i++) {
                void *elementPtr = runtimeVectorData.GetElementPointer(
                  i, fieldInstance.Field.ElementSize);
                if (!elementPtr)
                  continue;

                // Read the persistent Entity ID from our local copy
                uint64_t targetEntityID =
                  *reinterpret_cast<uint64_t *>(elementPtr);
                if (targetEntityID == 0)
                  continue;

                uint64_t classHash = Hash::GenerateFNVHash(
                  fieldInstance.Field.ElementTypeName);
                Ref<ScriptInstance> otherInstance =
                  GetEntityScriptInstance(targetEntityID, classHash);

                if (!otherInstance)
                  continue;

                // Write the runtime pointer into our local copy's slot
                void **slotPtr = reinterpret_cast<void **>(elementPtr);
                *slotPtr =
                  otherInstance->GetManagedObject()->RawMemory.data();
              }

              // 2. Pass the modified runtime copy to the instance initializer
              instance->m_Instance->InitializeVectorField(
                fieldInstance.Field.Name,
                instance->m_ScriptClass->m_ClassObject.get(),
                runtimeVectorData.Data, fieldInstance.Field.ElementSize);
              continue;
            }
          }
          if (fieldInstance.Field.Type == DataType::String) {
            // A std::string object: assigned, not byte-copied.
            if (std::string *text = instance->GetStringField(fieldInstance.Field.Name))
              *text = fieldInstance.StringData;
          } else if (fieldInstance.Field.Type != DataType::ScriptComponent) {
            instance->SetFieldDataInternal(
              fieldInstance.Field.Name,
              (void *)fieldInstance.TrivialData.Data,
              fieldInstance.Field.Size);
          } else {
            uint64_t classHash =
              Hash::GenerateFNVHash(fieldInstance.Field.TypeName);
            uint64_t targetEntityID =
              *(uint64_t *)fieldInstance.TrivialData.Data;
            Ref<ScriptInstance> otherInstance =
              GetEntityScriptInstance(targetEntityID, classHash);
            if (!otherInstance)
              continue;

            void *data = otherInstance->GetManagedObject()->RawMemory.data();
            instance->SetFieldDataInternal(fieldInstance.Field.Name, data,
                                             fieldInstance.Field.Size);
          }
        }
      }
    }
  }
}

void ScriptEngine::OnStartEntity(Entity entity) {
  CE_PROFILE_FUNCTION();
  auto &state = entity.GetComponent<ObjectStateComponent>();
  if (!state.Active)
    return;

  auto &scc = entity.GetComponent<ScriptComponentContainer>();

  UUID entUUID = entity.GetUUID();

  if (s_ScriptData->EntityInstances.find(entUUID) ==
    s_ScriptData->EntityInstances.end())
    return;

  auto &scriptInstances = s_ScriptData->EntityInstances[entUUID];

  for (auto &sc : scc.Scripts) {
    if (!sc.Active || sc.Loaded)
      continue;

    if (scriptInstances.find(sc.ScriptID) == scriptInstances.end())
      continue;

    auto &instance = scriptInstances[sc.ScriptID];
    instance->Invoke("OnStart");
    sc.Loaded = true;
  }
}

void ScriptEngine::LoadRuntimeScripts() {
  CE_PROFILE_FUNCTION();
  auto view = s_ScriptData->SceneContext->GetReg().view<ScriptComponentContainer>();
  // Instantiate All Scripts
  for (auto entityID : view) {
    Entity e = {entityID, s_ScriptData->SceneContext.get()};
    LoadEntityScriptInstances(e);
  }

  for (auto entityID : view) {
    Entity e = {entityID, s_ScriptData->SceneContext.get()};
    LoadEnityFieldInstances(e);
  }

  // Initialize all fields and data in case we use a script to enable the object
  // However, skip the start function
  for (auto entityID : view) {
    Entity e = {entityID, s_ScriptData->SceneContext.get()};
    OnStartEntity(e);
  }
}

void ScriptEngine::OnUpdate(Time time) {
  CE_PROFILE_FUNCTION();
  ExecuteCommandQueue();
  auto scene = s_ScriptData->SceneContext;
  if (!scene) return;

  float dt = time.deltaTime(); // passed by value (see ScriptClass::InvokeMethod)
  auto view = scene->GetReg().view<ScriptComponentContainer>();
  // Snapshot: a script may add or remove components while we iterate.
  std::vector<entt::entity> entities(view.begin(), view.end());

  for (auto id : entities) {
    if (!scene->GetReg().valid(id)) continue;
    Entity e{id, scene.get()};
    for (auto &s : GetActiveScriptInstances(e, true)) // active entity, enabled script, Start has run
      s->Invoke("OnUpdate", dt);
  }
}

void ScriptEngine::OnFixedUpdate(Time time) {
  CE_PROFILE_FUNCTION();
  ExecuteCommandQueue();

  auto view = s_ScriptData->SceneContext->GetReg().view<ScriptComponentContainer>();
  for (auto e : view) {
    Entity entity = {e, s_ScriptData->SceneContext.get()};
    auto &state = entity.GetComponent<ObjectStateComponent>();
    if (!state.SelfActive || !state.HierarchyActive)
      continue;
    ScriptEngine::GetMutable().OnFixedUpdateEntity(entity, time.deltaTime());
  }
}

void ScriptEngine::OnUpdateEntity(Entity e, float ts) {
  CE_PROFILE_FUNCTION();
  auto &scc = e.GetComponent<ScriptComponentContainer>();
  UUID entityUUID = e.GetUUID();
  for (auto &sc : scc.Scripts) {
    if (!sc.Active)
      continue;
    auto &instances = s_ScriptData->EntityInstances;
    if (instances.find(entityUUID) == instances.end()) {
      // (destroyed: its scripts went first, the object itself goes at the end of the frame)
      if (s_ScriptData->SceneContext && s_ScriptData->SceneContext->IsBeingDeleted(entityUUID))
        break;
      ScriptConsole::Write(ScriptConsole::Level::Critical, "Failed to find script instance " + std::to_string(entityUUID));
      CE_API_ERROR("Could not find script instance {}", (uint64_t)entityUUID);
      continue;
    }

    auto entityInstances = instances.at(entityUUID);
    for (auto &[scriptID, sc] : entityInstances) {
      Ref<ScriptInstance> instance = entityInstances[scriptID];
      instance->Invoke("OnUpdate", ts);
    }
  }
}

void ScriptEngine::OnFixedUpdateEntity(Entity e, float ts) {
  CE_PROFILE_FUNCTION();
  auto &scc = e.GetComponent<ScriptComponentContainer>();
  UUID entityUUID = e.GetUUID();
  for (auto &sc : scc.Scripts) {
    if (!sc.Active)
      continue;
    auto &instances = s_ScriptData->EntityInstances;
    if (instances.find(entityUUID) == instances.end()) {
      // (destroyed: its scripts went first, the object itself goes at the end of the frame)
      if (s_ScriptData->SceneContext && s_ScriptData->SceneContext->IsBeingDeleted(entityUUID))
        break;
      ScriptConsole::Write(ScriptConsole::Level::Critical, "Failed to find script instance " + std::to_string(entityUUID));
      CE_API_ERROR("Could not find script instance {}", (uint64_t)entityUUID);
      continue;
    }

    auto entityInstances = instances.at(entityUUID);
    for (auto &[scriptID, sc] : entityInstances) {
      Ref<ScriptInstance> instance = entityInstances[scriptID];
      instance->Invoke("OnFixedUpdate", ts);
    }
  }
}

void ScriptEngine::ExecuteCommandQueue() {
  CE_PROFILE_FUNCTION();
  std::vector<std::function<void()>> copy;
  {
    std::scoped_lock<std::mutex> lock(m_CommandQueueMutex);
    copy = m_CommandQueue;
    m_CommandQueue.clear();
  }

  for (auto &function : copy)
    function();
}

void ScriptEngine::DeleteEntity(Entity entity) {
  CE_PROFILE_FUNCTION();
  // By UUID, read now: the scene may destroy the entity itself before this runs.
  const UUID id = entity.GetUUID();
  std::scoped_lock<std::mutex> lock(m_CommandQueueMutex);
  m_CommandQueue.push_back([this, id]() {
    auto it = s_ScriptData->EntityInstances.find(id);
    if (it != s_ScriptData->EntityInstances.end()) {
      ExternalRendering::FinishGPUWork(); // (as when play stops)
      for (auto &[scriptID, script] : it->second) {
        script->Invoke("OnDelete");
        script->Invoke("OnDestroy"); // (its object is going: the same as when play stops)
      }
      s_ScriptData->EntityInstances.erase(it); // destructors destroy the instances
    }

    // Field instances are an edit-time structure
    if (!s_ScriptData->SceneContext->IsRunning())
      s_ScriptData->EntityScriptFields.erase(id);
  });
}

void ScriptEngine::DispatchCollisionEvent(UUID uuidA, UUID uuidB, CollisionType type) {
  CE_PROFILE_FUNCTION();
  auto scene = s_ScriptData->SceneContext;
  if (!scene || type == CollisionType::None) return;

  auto notify = [&](UUID self, UUID other) {
    Entity e = scene->GetEntityByUUID(self);
    if (!e) return;

    bool isTrigger = false;
    if (e.HasComponent<BoxCollider2DComponent>())
      isTrigger = e.GetComponent<BoxCollider2DComponent>().IsTrigger;
    else if (e.HasComponent<CircleCollider2DComponent>())
      isTrigger = e.GetComponent<CircleCollider2DComponent>().IsTrigger;
    else if (e.HasComponent<BoxCollider3DComponent>())
      isTrigger = e.GetComponent<BoxCollider3DComponent>().IsTrigger;
    else if (e.HasComponent<SphereCollider3DComponent>())
      isTrigger = e.GetComponent<SphereCollider3DComponent>().IsTrigger;
    else if (e.HasComponent<CapsuleCollider3DComponent>())
      isTrigger = e.GetComponent<CapsuleCollider3DComponent>().IsTrigger;
    else if (e.HasComponent<MeshCollider3DComponent>())
      isTrigger = e.GetComponent<MeshCollider3DComponent>().IsTrigger;

    const char *method = type == CollisionType::Begin
        ? (isTrigger ? "OnTriggerEnter" : "OnCollisionEnter")
        : (isTrigger ? "OnTriggerExit" : "OnCollisionExit");

    for (auto &s : GetActiveScriptInstances(e, true))
      s->Invoke(method, other.uuid());
  };

  notify(uuidA, uuidB);
  notify(uuidB, uuidA);
}

Ref<Scene> ScriptEngine::GetSceneContext() {
  CE_PROFILE_FUNCTION();
  return s_ScriptData->SceneContext;
}

Ref<ScriptInstance>
ScriptEngine::GetEntityScriptInstance(const UUID &entityID,
                                      const UUID &scriptID) {
  CE_PROFILE_FUNCTION();
  auto &instances = s_ScriptData->EntityInstances;
  if (instances.find(entityID) == instances.end()) {
    return nullptr;
  }

  auto &entityScriptInstances = instances[entityID];
  if (entityScriptInstances.find(scriptID) == entityScriptInstances.end()) {
    return nullptr;
  }

  return entityScriptInstances[scriptID];
}

const FieldMap &ScriptEngine::GetInitializedFields(const UUID &entityID,
                                                   const UUID &scriptID) const {
  CE_PROFILE_FUNCTION();
  static FieldMap s_EmptyFieldMap = {};
  auto &instances = s_ScriptData->EntityScriptFields;
  if (instances.find(entityID) == instances.end()) {
    return s_EmptyFieldMap;
  }

  auto &entityScriptInstances = instances[entityID];
  if (entityScriptInstances.find(scriptID) == entityScriptInstances.end()) {
    return s_EmptyFieldMap;
  }

  return entityScriptInstances[scriptID];
}

std::unordered_map<UUID, Ref<ScriptClass>> &ScriptEngine::GetScriptClasses() {
  CE_PROFILE_FUNCTION();
  return s_ScriptData->EntityClasses;
}

Ref<ScriptClass> ScriptEngine::GetScriptClass(const char *className) {
  CE_PROFILE_FUNCTION();
  uint64_t hash = Hash::GenerateFNVHash(className);
  if (s_ScriptData->EntityClasses.find(hash) !=
      s_ScriptData->EntityClasses.end())
    return s_ScriptData->EntityClasses.at(hash);

  return nullptr;
}

ScriptFieldMap &ScriptEngine::GetScriptFieldMap(Entity entity) {
  CE_PROFILE_FUNCTION();
  CE_API_ASSERT(entity, "Invalid Entity!");
  return GetScriptFieldMap(entity.GetUUID());
}

ScriptFieldMap &ScriptEngine::GetScriptFieldMap(UUID uuid) {
  CE_PROFILE_FUNCTION();
  CE_API_ASSERT(uuid, "Invalid Entity!");
  return s_ScriptData->EntityScriptFields[uuid];
}
void ScriptEngine::CopyScriptFields(Entity src, Entity dst, bool keepEdits) {
  CE_PROFILE_FUNCTION();
  if (!s_ScriptData->EntityScriptFields.contains(src.GetUUID())) {
    return;
  }

  // The prefab's values win unless the instance's own script was edited (its PrefabDirty, not
  // the prefab's), and they overwrite: an instance saved with no values (or stale ones) kept
  // them for good with emplace.
  const auto *dstScripts = dst.HasComponent<ScriptComponentContainer>()
                               ? &dst.GetComponent<ScriptComponentContainer>().Scripts : nullptr;
  for (auto &[scriptID, scriptFields] : s_ScriptData->EntityScriptFields[src.GetUUID()]) {
    bool dirty = false;
    if (keepEdits && dstScripts)
      for (auto &script : *dstScripts)
        if (script.ScriptID == scriptID && script.PrefabDirty) {
          dirty = true;
          break;
        }
    if (!dirty)
      s_ScriptData->EntityScriptFields[dst.GetUUID()][scriptID] = scriptFields;
  }
}

void ScriptEngine::CopyScriptFieldsFor(Entity src, Entity dst, UUID scriptID) {
  CE_PROFILE_FUNCTION();
  auto srcFields = s_ScriptData->EntityScriptFields.find(src.GetUUID());
  if (srcFields == s_ScriptData->EntityScriptFields.end())
    return;
  auto field = srcFields->second.find(scriptID);
  if (field == srcFields->second.end()) {
    s_ScriptData->EntityScriptFields[dst.GetUUID()].erase(scriptID);
    return;
  }
  s_ScriptData->EntityScriptFields[dst.GetUUID()][scriptID] = field->second; // overwrite, unlike emplace
}

void ScriptEngine::CapyInit() {
  CE_PROFILE_FUNCTION();
  s_MainThread = std::this_thread::get_id();
  Capybara::Capybara::Init();
  Capybara::Jit::SetDiagnosticCallback(CollectDiagnostic);
  // Compiling / linking / reading types: each a step of the loading screen's plan (PlanLoadWork).
  Capybara::Jit::SetProgressCallback(ReportProgress);

  // Another project's scripts may be loaded: what points into them goes before they're unloaded.
  ClearEditorInstances();
  EditorScripting::OnScriptsUnloading();
  Physics::Get().OnScriptsUnloading(); // (engines scripts registered go with them)

  // A shipped game: its scripts were built with it. Loaded as they are: no compiler, no sources.
  if (IsPrebuilt()) {
    Capybara::Capybara::SetExternalLibrary(s_PrebuiltCore, s_PrebuiltHeaders);
    if (!s_PrebuiltScripts.empty() && !Capybara::Capybara::LoadPrebuilt(s_PrebuiltScripts, s_PrebuiltLayouts))
      CE_API_ERROR("Couldn't load the game's scripts ({})", s_PrebuiltScripts.string());
    return;
  }

  Capybara::Jit::SetBuildDirectory(Project::GetAssetDirectory() / ".capy");
  Capybara::Capybara::SetExternalLibrary(ScriptEngine::ScriptCoreLibrary(), Application::Get().GetMainPath() / "CatScriptCore/src");
  // Scripts may implement a physics engine (CatPhysics::Backend): its header is theirs to include.
  Capybara::Capybara::SetExtraIncludeDirectories({Application::Get().GetMainPath() / "CatPhysics/include"});
  // (and the system libraries packages' scripts link: the runtime comes here without PlanLoadWork)
  PackageManager::ApplyScriptBuildFlags();
  Capybara::Jit::Init(Project::GetAssetDirectory());

  // Scripts changed since the project was last open compile on a worker thread, while this
  // one keeps the loading screen drawn (and the window responsive) between compiler steps.
  Capybara::Jit::StartCompileOutdated();
  while (Capybara::Jit::IsCompiling()) {
    FlushProgress();
    LoadingScreen::Status(GetCompileStatus().empty() ? std::string("Compiling scripts") : GetCompileStatus());
    std::this_thread::sleep_for(std::chrono::milliseconds(16));
  }
  FlushProgress();
  {
    std::scoped_lock lock(s_ProgressMutex);
    s_CompileStatus.clear();
  }
  FlushDiagnostics(/*finished*/ true, /*succeeded*/ true); // from the initial compile, if it ran
}

void ScriptEngine::CapyShutdown() { CE_PROFILE_FUNCTION(); Capybara::Capybara::Shutdown(); }

void ScriptEngine::LoadBinaryClasses(bool reloadLibrary) {
  CE_PROFILE_FUNCTION();
  // Everything that points into the old library goes first.
  ClearEditorInstances();
  s_ScriptData->ContextMenus.clear();
  s_ScriptData->EntityClasses.clear();
  // (Not a built game's: CapyInit loaded its prebuilt scripts, and there's no .capy library or
  // script source to load in their place.)
  if (reloadLibrary && !IsPrebuilt()) {
    EditorScripting::OnScriptsUnloading(); // (a fresh load re-registers them)
    Physics::Get().OnScriptsUnloading();
    Capybara::Capybara::ReloadLibrary(Project::GetAssetDirectory() / ".capy/CapyRuntimeLib.so");
  }

  const auto &capyClasses = Capybara::Capybara::GetClasses();

  // Signatures and the set of engine types can change with any rebuild.
  m_CallableMethodCache.clear();
  m_EngineTypeNames =
      CollectEngineTypeNames(IsPrebuilt() ? s_PrebuiltHeaders : Application::Get().GetMainPath() / "CatScriptCore/src");

  for (auto &[className, classObj] : capyClasses) {
    if (classObj->Visibility == Capybara::MemberVisibility::Private ||
        classObj->Visibility == Capybara::MemberVisibility::Protected)
      continue;
    // CatScriptCore's own types (components, Object, the *Proxy helpers) come through the
    // script library's reflection too, but they can't be attached as scripts.
    // Templates can't be attached as scripts either (there's no one type to create).
    if (IsEngineScriptType(className) || className.find('<') != std::string::npos)
      continue;
    Ref<ScriptClass> scriptClass = CreateRef<ScriptClass>(className);
    uint32_t scriptHash = Hash::GenerateFNVHash(className);

    // 1. Populate scriptClass fields ordered/mapped by ByteOffset for
    // execution/layout
    for (auto it = classObj->Fields.rbegin(); it != classObj->Fields.rend();
         ++it) {
      auto field = *it;
      if (field.Visibility == Capybara::MemberVisibility::Private ||
          field.Visibility == Capybara::MemberVisibility::Protected) {
        // Not editable or saved; listed for the inspector's debug view.
        auto lookup = s_DataTypeLookup.find(field.TypeName);
        scriptClass->m_DebugFields.push_back(
            {field.Name, field.TypeName, lookup != s_DataTypeLookup.end() ? lookup->second : DataType::ScriptComponent,
             field.SizeInBytes, field.Visibility == Capybara::MemberVisibility::Protected});
        continue;
      }
      // Assume any data that isn't apart of the listed components is a script
      // class name
      DataType type = DataType::ScriptComponent;
      if (s_DataTypeLookup.find(field.TypeName) != s_DataTypeLookup.end()) {
        type = s_DataTypeLookup.at(field.TypeName);
      }

      DataType elementType = DataType::ScriptComponent;
      if (field.IsVector && (s_DataTypeLookup.find(field.ElementTypeName) !=
                             s_DataTypeLookup.end())) {
        elementType = s_DataTypeLookup.at(field.ElementTypeName);
      }

      std::string name = field.Name;
      auto trimWhitespace = [](std::string &str) {
        size_t first = str.find_first_not_of(" \t\n\r");
        if (first == std::string::npos) {
          str.clear();
          return;
        }
        size_t last = str.find_last_not_of(" \t\n\r");
        str = str.substr(first, (last - first + 1));
      };

      // 1. Clean field.TypeName
      if (field.TypeName.find('*') != std::string::npos) {
        field.TypeName = field.TypeName.substr(0, field.TypeName.find('*'));
        trimWhitespace(field.TypeName);
      }

      // 2. Clean field.ElementTypeName
      if (!field.ElementTypeName.empty() &&
          field.ElementTypeName.find('*') != std::string::npos) {
        field.ElementTypeName =
            field.ElementTypeName.substr(0, field.ElementTypeName.find('*'));
        trimWhitespace(field.ElementTypeName);
      }

      uint64_t fieldHash = Hash::GenerateFNVHash(field.Name);

      ScriptField f = {name,
                       type,
                       field.TypeName,
                       field.SizeInBytes,
                       field.IsVector,
                       elementType,
                       field.ElementTypeName,
                       field.ElementSizeInBytes,
                       field.ElementCount,
                       field.DefaultValue};

      scriptClass->m_Fields[fieldHash] = f;
    }

    s_ScriptData->EntityClasses.emplace(scriptHash, scriptClass);
  }

  // CE_FIELD settings and CE_CONTEXT_MENU labels: generated member functions that report them
  // when called (on a scratch object of the class).
  for (auto &[hash, scriptClass] : s_ScriptData->EntityClasses) {
    auto classObject = scriptClass->m_ClassObject;
    std::vector<std::string> settings, menus;
    for (const auto &method : classObject->Methods) {
      if (method.Name.rfind("CE_FieldSettings_", 0) == 0)
        settings.push_back(method.Name);
      else if (method.Name.rfind("CE_ContextMenu_", 0) == 0)
        menus.push_back(method.Name);
    }
    if (settings.empty() && menus.empty())
      continue;
    auto scratch = scriptClass->Instantiate(0);
    if (!scratch)
      continue;
    for (const std::string &method : settings) {
      const std::string fieldName = method.substr(std::strlen("CE_FieldSettings_"));
      for (auto &[fieldHash, field] : scriptClass->m_Fields) {
        if (field.Name != fieldName)
          continue;
        EditorScripting::BeginFieldSettings(&field.Settings);
        scriptClass->InvokeMethod<void>(method, scratch);
        EditorScripting::EndFieldSettings();
      }
    }
    for (const std::string &method : menus) {
      std::string label;
      EditorScripting::BeginContextQuery(&label);
      scriptClass->InvokeMethod<void>(method, scratch);
      EditorScripting::EndContextQuery();
      s_ScriptData->ContextMenus[scriptClass->GetClassName()].push_back(
          {label.empty() ? method.substr(std::strlen("CE_ContextMenu_")) : label, method});
    }
    scriptClass->Destroy(scratch);
  }

  // 2. Clean up and synchronize entity field instances across all entities. Not when no library
  // loaded (it failed to load, or a compile broke it): every class would look deleted and every
  // script's saved values would go, to be saved over the scene.
  if (capyClasses.empty())
    return;
  for (auto entityIt = s_ScriptData->EntityScriptFields.begin();
       entityIt != s_ScriptData->EntityScriptFields.end();) {
    auto &[entityUUID, scriptFieldMap] = *entityIt;

    for (auto scriptIt = scriptFieldMap.begin();
         scriptIt != scriptFieldMap.end();) {
      uint64_t scriptHash = scriptIt->first;
      auto &fieldInstanceMap = scriptIt->second;

      // If the script class no longer exists at all, drop its field entries
      if (s_ScriptData->EntityClasses.find(scriptHash) ==
          s_ScriptData->EntityClasses.end()) {
        scriptIt = scriptFieldMap.erase(scriptIt);
        continue;
      }

      Ref<ScriptClass> scriptClass = s_ScriptData->EntityClasses.at(scriptHash);

      // Build a set of currently valid field hashes for this script class
      std::unordered_set<uint64_t> validFieldHashes;
      for (const auto &[fieldID, field] : scriptClass->m_Fields) {
        validFieldHashes.insert(fieldID);
      }

      // Prune any stored field instance that no longer exists in the compiled
      // code
      for (auto fieldIt = fieldInstanceMap.begin();
           fieldIt != fieldInstanceMap.end();) {
        uint64_t fieldHash = fieldIt->first;
        if (validFieldHashes.find(fieldHash) == validFieldHashes.end()) {
          fieldIt =
              fieldInstanceMap.erase(fieldIt); // Field was deleted or renamed!
        } else {
          ++fieldIt;
        }
      }

      // Clean up empty script maps if no instances remain
      if (fieldInstanceMap.empty()) {
        scriptIt = scriptFieldMap.erase(scriptIt);
      } else {
        ++scriptIt;
      }
    }

    // Clean up entity entry if it has no active scripts left
    if (scriptFieldMap.empty()) {
      entityIt = s_ScriptData->EntityScriptFields.erase(entityIt);
    } else {
      ++entityIt;
    }
  }
}

////////////////////////////////////////////////////////////////////////////
// Script Class ////////////////////////////////////////////////////////////
////////////////////////////////////////////////////////////////////////////

// ---------------------------------------------------------------------------- edit mode

bool ScriptEngine::ClassHasMethod(const std::string &className, const std::string &method) {
  CE_PROFILE_FUNCTION();
  auto it = s_ScriptData->EntityClasses.find(Hash::GenerateFNVHash(className));
  return it != s_ScriptData->EntityClasses.end() && it->second && it->second->m_Methods.contains(method);
}

const std::vector<ScriptEngine::ContextMenuAction> &ScriptEngine::GetContextMenuActions(const std::string &className) {
  CE_PROFILE_FUNCTION();
  static const std::vector<ContextMenuAction> kNone;
  auto it = s_ScriptData->ContextMenus.find(className);
  return it != s_ScriptData->ContextMenus.end() ? it->second : kNone;
}

void ScriptEngine::ClearEditorInstances() { CE_PROFILE_FUNCTION(); s_ScriptData->EditorInstances.clear(); }

// The value a field shows in the inspector: what was set there, or the class default.
static const void *StoredFieldBytes(const ScriptField &field, const FieldMap *fields, uint64_t fieldHash) {
  CE_PROFILE_FUNCTION();
  if (fields) {
    auto it = fields->find(fieldHash);
    if (it != fields->end() && it->second.TrivialData.Data && it->second.TrivialData.Size >= field.Size)
      return it->second.TrivialData.Data;
  }
  return field.DefaultValue.size() >= field.Size ? field.DefaultValue.data() : nullptr;
}

static bool IsPlainField(const ScriptField &field) {
  CE_PROFILE_FUNCTION();
  // References to other scripts are runtime pointers, and vectors own heap memory: neither is
  // mirrored into edit-mode objects.
  return !field.IsVector && field.Type != DataType::ScriptComponent && field.Type != DataType::String;
}

Ref<ScriptInstance> ScriptEngine::GetEditorInstance(Entity entity, const ScriptComponent &script) {
  CE_PROFILE_FUNCTION();
  if (!entity || script.ClassName.empty())
    return nullptr;
  auto classIt = s_ScriptData->EntityClasses.find(Hash::GenerateFNVHash(script.ClassName));
  if (classIt == s_ScriptData->EntityClasses.end() || !classIt->second)
    return nullptr;
  const Ref<ScriptClass> &scriptClass = classIt->second;

  Ref<ScriptInstance> &instance = s_ScriptData->EditorInstances[entity.GetUUID()][script.ScriptID];
  if (!instance || instance->GetScriptClass() != scriptClass)
    instance = CreateRef<ScriptInstance>(scriptClass, entity);

  // Push the inspector's values in, so the script sees what the inspector shows.
  const FieldMap *fields = nullptr;
  if (auto e = s_ScriptData->EntityScriptFields.find(entity.GetUUID()); e != s_ScriptData->EntityScriptFields.end())
    if (auto f = e->second.find(script.ScriptID); f != e->second.end())
      fields = &f->second;
  for (const auto &[fieldHash, field] : scriptClass->m_Fields) {
    if (field.Type == DataType::String) {
      std::string *text = instance->GetStringField(field.Name);
      if (!text)
        continue;
      auto stored = fields ? fields->find(fieldHash) : FieldMap::const_iterator{};
      *text = fields && stored != fields->end() ? stored->second.StringData : field.DefaultString();
    } else if (IsPlainField(field)) {
      if (const void *bytes = StoredFieldBytes(field, fields, fieldHash))
        if (void *target = instance->GetFieldPointer(field.Name))
          std::memcpy(target, bytes, field.Size);
    }
  }
  return instance;
}

bool ScriptEngine::PullEditorFields(Entity entity, const ScriptComponent &script, const Ref<ScriptInstance> &instance) {
  CE_PROFILE_FUNCTION();
  if (!entity || !instance)
    return false;
  const Ref<ScriptClass> &scriptClass = instance->GetScriptClass();
  FieldMap &fields = s_ScriptData->EntityScriptFields[entity.GetUUID()][script.ScriptID];
  bool changed = false;
  for (const auto &[fieldHash, field] : scriptClass->m_Fields) {
    auto getOrCreate = [&]() -> ScriptFieldInstance & {
      ScriptFieldInstance &sfi = fields[fieldHash];
      if (sfi.Field.Name.empty()) {
        sfi.Field = field;
        if (field.Type == DataType::String) {
          sfi.StringData = field.DefaultString();
        } else if (!field.IsVector) {
          sfi.TrivialData.Allocate(field.Size);
          if (field.DefaultValue.size() >= field.Size)
            sfi.TrivialData.Write(field.DefaultValue.data(), field.Size);
        }
      }
      return sfi;
    };
    if (field.Type == DataType::String) {
      const std::string *text = instance->GetStringField(field.Name);
      if (!text)
        continue;
      auto stored = fields.find(fieldHash);
      const std::string current = stored != fields.end() && !stored->second.Field.Name.empty()
                                      ? stored->second.StringData
                                      : field.DefaultString();
      if (*text != current) {
        getOrCreate().StringData = *text;
        changed = true;
      }
    } else if (IsPlainField(field)) {
      const void *now = instance->GetFieldPointer(field.Name);
      const void *stored = StoredFieldBytes(field, &fields, fieldHash);
      if (!now || (stored && std::memcmp(now, stored, field.Size) == 0))
        continue;
      getOrCreate().TrivialData.Write(now, field.Size);
      changed = true;
    }
  }
  return changed;
}

ScriptClass::ScriptClass(const std::string &className)
    : m_ClassName(className) {
  CE_PROFILE_FUNCTION();
  m_ClassObject = Capybara::Capybara::GetClass(className);
  CE_API_ASSERT(m_ClassObject, "Class is null!");

  for (auto &method : m_ClassObject->Methods) {
    if (method.Visibility == Capybara::MemberVisibility::Private ||
      method.Visibility == Capybara::MemberVisibility::Protected)
      continue; // place this at the top of the loop, before the Start/Update checks

    m_Methods.insert(method.Name);
    for (const auto &h : kUIHandlers) {
      if (method.Name == h.Method) {
        m_UIHandlerBits |= 1u << (uint32_t)h.Type;
      }
    }
  }
}

Ref<Capybara::CapyObject::Instance> ScriptClass::Instantiate(UUID entityID) {
  CE_PROFILE_FUNCTION();
  CE_API_ASSERT(m_ClassObject, "Class is null!");
  auto instance = m_ClassObject->CreateInstance();
  instance->SetField("m_EntityID", entityID.uuid(), m_ClassObject.get());
  return instance;
}

void ScriptClass::Destroy(Ref<Capybara::CapyObject::Instance> instance) {
  CE_PROFILE_FUNCTION();
  CE_API_ASSERT(m_ClassObject, "Class is null!");
  m_ClassObject->DestroyInstance(instance);
}

////////////////////////////////////////////////////////////////////////////
// Script Instance /////////////////////////////////////////////////////////
////////////////////////////////////////////////////////////////////////////

ScriptInstance::ScriptInstance(Ref<ScriptClass> scriptClass, Entity entity)
    : m_ScriptClass(scriptClass) {
  CE_PROFILE_FUNCTION();
  m_Instance = scriptClass->Instantiate(entity.GetUUID());
  CE_ASSERT(m_Instance);
}

ScriptInstance::~ScriptInstance() {
  CE_PROFILE_FUNCTION();
  DestroyInstance();
}
void ScriptInstance::DestroyInstance() {
  CE_PROFILE_FUNCTION();
  if (!m_Instance) return;
  m_ScriptClass->Destroy(m_Instance);
  m_Instance = nullptr;
}

bool ScriptInstance::InvokeUIEvent(const UIEvent &ev) {
  CE_PROFILE_FUNCTION(); 
  auto &c = *m_ScriptClass;
  const int32_t button = ev.Button;
  switch (ev.Type) {
    case UIEventType::PointerEnter: c.InvokeMethod<void>("OnPointerEnter", m_Instance); break;
    case UIEventType::PointerExit:  c.InvokeMethod<void>("OnPointerExit", m_Instance); break;
    case UIEventType::PointerDown:  c.InvokeMethod<void>("OnPointerDown", m_Instance, button); break;
    case UIEventType::PointerUp:    c.InvokeMethod<void>("OnPointerUp", m_Instance, button); break;
    case UIEventType::PointerClick: c.InvokeMethod<void>("OnPointerClick", m_Instance, button, (int32_t)ev.ClickCount); break;
    case UIEventType::BeginDrag:    c.InvokeMethod<void>("OnBeginDrag", m_Instance, button); break;
    case UIEventType::Drag:         c.InvokeMethod<void>("OnDrag", m_Instance, button, ev.Delta.x, ev.Delta.y); break;
    case UIEventType::EndDrag:      c.InvokeMethod<void>("OnEndDrag", m_Instance, button); break;
    case UIEventType::Scroll:       c.InvokeMethod<void>("OnScroll", m_Instance, ev.Delta.x, ev.Delta.y); break;
    case UIEventType::Select:       c.InvokeMethod<void>("OnSelect", m_Instance); break;
    case UIEventType::Deselect:     c.InvokeMethod<void>("OnDeselect", m_Instance); break;
    case UIEventType::Submit:       c.InvokeMethod<void>("OnSubmit", m_Instance); break;
    case UIEventType::Cancel:       c.InvokeMethod<void>("OnCancel", m_Instance); break;
    case UIEventType::Move:
      return c.InvokeMethod<bool>("OnMove", m_Instance, (int32_t)ev.Direction);
    case UIEventType::ValueChanged:   c.InvokeMethod<void>("OnValueChanged", m_Instance, ev.Value); break;
    case UIEventType::OptionSelected: c.InvokeMethod<void>("OnOptionSelected", m_Instance, (int32_t)ev.Index); break;
  }
  return false;
}

} // namespace CatEngine
