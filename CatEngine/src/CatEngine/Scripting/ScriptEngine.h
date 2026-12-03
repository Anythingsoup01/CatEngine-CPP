#pragma once

#include "ScriptEntityStorage.h"

#include "CatEngine/Core/Buffer.h"
#include "CatEngine/Core/UUID.h"
#include "CatEngine/Scene/Entity.h"
#include "CatEngine/Scene/Components/UI/UIEvents.h"

#include <Capybara/Core/ReflectionTypes.h>

namespace CatEngine {

// A script method an editor-configured event may call: public, and taking no argument or one
// bool / int / float / const std::string&. Those are the shapes the call can be marshalled
// for; anything else would be undefined behaviour, so it is never offered.
struct UICallableMethod {
  std::string Name;
  UIArgType Argument = UIArgType::None;
  bool ByReference = false; // const T& parameter: passed as a pointer to the value
  std::string Signature;    // for display, e.g. "Open(float)", "ApplyHealth(const float&)"
};

enum class CollisionType {
  None = 0,
  Begin,
  End,
};


////////////////////////////////////////////////////////////////////////////
// Script Class ////////////////////////////////////////////////////////////
////////////////////////////////////////////////////////////////////////////

class ScriptClass {
public:
  ScriptClass() = default;
  ScriptClass(const std::string &className);

  Ref<Capybara::CapyObject::Instance> Instantiate(UUID entityID);
  void Destroy(Ref<Capybara::CapyObject::Instance> instance);

  // Arguments are passed on as decayed copies. Capybara picks each libffi type from the
  // deduced argument type and treats any reference as a pointer, so forwarding a named
  // `float ts` (deduced float&) sent its address in an integer register and the script read
  // garbage from xmm0. A prvalue deduces as the plain type. To pass a const& parameter, pass a
  // pointer to the value explicitly.
  template <typename Ret, typename... Args>
  Ret InvokeMethod(const std::string &methodName,
                   Ref<Capybara::CapyObject::Instance> instance,
                   Args &&...args) {
    return instance->Invoke<Ret>(methodName, m_ClassObject.get(), static_cast<std::decay_t<Args>>(args)...);
  }

  const char *GetClassName() const { return m_ClassName.c_str(); }
  // What its Required(...) statements name: components and scripts an object with it must have.
  const std::vector<std::string> &GetRequired() const {
    static const std::vector<std::string> none;
    return m_ClassObject ? m_ClassObject->Required : none;
  }

  const std::unordered_map<UUID, ScriptField> &GetFields() const {
    return m_Fields;
  }

  // Private / protected fields (inherited ones included): never saved or edited, only shown by
  // the inspector's debug view.
  struct DebugField {
    std::string Name, TypeName;
    DataType Type = DataType::ScriptComponent;
    uint64_t Size = 0;
    bool Protected = false;
  };
  const std::vector<DebugField> &GetDebugFields() const { return m_DebugFields; }

private:
  const std::string m_ClassName;

  std::unordered_set<std::string> m_Methods;
  uint32_t m_UIHandlerBits = 0;

  std::unordered_map<UUID, ScriptField> m_Fields;
  std::vector<DebugField> m_DebugFields;
  Ref<Capybara::CapyObject> m_ClassObject;

  friend class ScriptEngine;
  friend class ScriptInstance;
};

////////////////////////////////////////////////////////////////////////////
// Script Instance /////////////////////////////////////////////////////////
////////////////////////////////////////////////////////////////////////////

class ScriptInstance {
public:
  ScriptInstance(Ref<ScriptClass> scriptClass, Entity entity);
  ~ScriptInstance();

  void DestroyInstance();

  bool HasMethod(const std::string &name) { return m_ScriptClass->m_Methods.contains(name); }
  bool InvokeUIEvent(const UIEvent &ev);       // returns "consumed"

  template <typename Ret = void, typename... Args>
  Ret Invoke(const std::string &name, Args &&...args) {
    if constexpr (std::is_void_v<Ret>) {
      if (HasMethod(name))
        m_ScriptClass->InvokeMethod<void>(name.c_str(), m_Instance, std::forward<Args>(args)...);
    } else {
      if (!HasMethod(name)) return Ret{};
      return m_ScriptClass->InvokeMethod<Ret>(name.c_str(), m_Instance, std::forward<Args>(args)...);
    }
  }

  Ref<ScriptClass> GetScriptClass() { return m_ScriptClass; }

  template <typename T> T GetFieldData(const std::string &name) {
    static_assert(sizeof(T) <= 128, "Type to large!");
    bool success = GetFieldDataInternal(name, &s_FieldValueBuffer);
    if (success)
      return *(T *)s_FieldValueBuffer;

    return T();
  }

  template <typename T> void SetFieldData(const std::string &name, T &value) {
    static_assert(sizeof(T) <= 128, "Type to large!");
    SetFieldDataInternal(name, value);
  }

  VectorBuffer GetVectorFieldData(const std::string &name) {
    VectorBuffer out;
    GetVectorFieldDataInternal(name, &out);
    return out;
  }

  Ref<Capybara::CapyObject::Instance> GetManagedObject() { return m_Instance; }

  // A field's memory inside the object (null if there's no such field). std::string fields can be
  // edited through it directly: the engine and scripts share the C++ runtime.
  void *GetFieldPointer(const std::string &name) {
    return m_Instance ? m_Instance->GetFieldPtr(name, m_ScriptClass->m_ClassObject.get()) : nullptr;
  }
  std::string *GetStringField(const std::string &name) { return static_cast<std::string *>(GetFieldPointer(name)); }

private:
  template <typename T>
  bool GetFieldDataInternal(const std::string &name, T *buffer) {
    m_Instance->GetField(name, m_ScriptClass->m_ClassObject.get(), buffer);
    if (!buffer)
      return false;

    return true;
  }

  template <typename T>
  bool SetFieldDataInternal(const std::string &name, T &value) {
    if (m_Instance->SetField(name, value, m_ScriptClass->m_ClassObject.get())) {
      return true;
    }

    return false;
  }

  bool GetFieldDataInternal(const std::string &name, void *buffer,
                            const uint64_t &size) {
    m_Instance->GetFieldVoid(name, m_ScriptClass->m_ClassObject.get(), buffer,
                             size);
    if (!buffer)
      return false;

    return true;
  }

  bool SetFieldDataInternal(const std::string &name, void *value,
                            const uint64_t &size) {
    if (m_Instance->SetFieldVoid(name, m_ScriptClass->m_ClassObject.get(),
                                 value, size)) {
      return true;
    }

    return false;
  }

  bool GetVectorFieldDataInternal(const std::string &name, VectorBuffer *out) {
    std::vector<uint8_t> tmp;
    if (m_Instance->GetFieldVector(name, m_ScriptClass->m_ClassObject.get(),
                                   &tmp)) {
      *out = VectorBuffer(tmp);
      return true;
    }

    return false;
  }

private:
  Ref<ScriptClass> m_ScriptClass;

  Ref<Capybara::CapyObject::Instance> m_Instance = nullptr;

  static inline char s_FieldValueBuffer[8];

  friend class ScriptEngine;
  friend struct ScriptFieldInstance;
};


class ScriptEngine {
public:
  ScriptEngine();

  void Init();
  // The steps Init will take (scripts to compile, linking, reading their types), for a loading
  // screen's plan. Points the compiler at the open project.
  size_t PlanLoadWork();
  void Shutdown();

  void SetSceneContext(Ref<Scene> scene);
  void OnRuntimeStop();

  // Hot reload, in edit mode: starts compiling changed scripts on a worker thread (Capybara's
  // Jit::PollAsync) and, once a build is done, loads it. Never waits for the compiler.
  void PollJIT();
  // Whether scripts are compiling in the background, and what's being done ("Compiling
  // Player.cpp"), for the status bar.
  static bool IsCompiling();
  static std::string GetCompileStatus();

  bool ScriptClassExists(const std::string_view &className);

  std::vector<Ref<ScriptInstance>> GetActiveScriptInstances(Entity entity, bool requireLoaded = false);
  Ref<ScriptInstance> FindScript(Entity entity, std::string_view className);

  bool DispatchUIEvent(Entity target, const UIEvent &ev);

  // Editor-configured event calls (see UIEvents.h).
  std::vector<UICallableMethod> GetUICallableMethods(const std::string &className);
  std::vector<std::string> GetScriptClassNames();
  // Calls `method` on the entity's live `className` script. False if it isn't there.
  bool InvokeUICall(Entity e, const std::string &className, const std::string &method, const UIArgument &arg);

  // Types declared by CatScriptCore (components, Object, the *Proxy helpers...). They are
  // reflected out of the script library like any class, but they aren't scripts.
  // CatScriptCore's own types (components, Object, proxies, formatters...), template
  // instantiations of them included (Property<Vector3> is Property's).
  bool IsEngineScriptType(const std::string &name) const {
    return m_EngineTypeNames.contains(name.substr(0, name.find('<')));
  }
  bool HasUIHandler(Entity e, uint32_t eventBits);

  // Call a public method on one named script. Returns whether it was called.
  template <typename... Args>
  bool Invoke(Entity e, std::string_view cls, const std::string &method, Args &&...args) {
    auto s = FindScript(e, cls);
    if (!s || !s->HasMethod(method)) return false;
    s->Invoke<void>(method, std::forward<Args>(args)...);
    return true;
  }

  template <typename Ret, typename... Args>
  std::optional<Ret> InvokeReturn(Entity e, std::string_view cls, const std::string &method, Args &&...args) {
    auto s = FindScript(e, cls);
    if (!s || !s->HasMethod(method)) return std::nullopt;
    return s->Invoke<Ret>(method, std::forward<Args>(args)...);
  }

  // SendMessage-style: calls the method on every live script of the entity that has it.
  template <typename... Args>
  int Broadcast(Entity e, const std::string &method, Args &&...args) {
    int n = 0;
    for (auto &s : GetActiveScriptInstances(e))
    if (s->HasMethod(method)) { s->Invoke<void>(method, args...); ++n; }
    return n;
  }

  void LoadEntityScriptInstances(Entity entity);
  void LoadEnityFieldInstances(Entity entity);
  void OnStartEntity(Entity entity);

  void LoadRuntimeScripts();

  void OnUpdate(Time time);
  void OnFixedUpdate(Time time);

  void DeleteEntity(Entity entity);

  void DispatchCollisionEvent(UUID entityA, UUID entityB, CollisionType type);

  Ref<Scene> GetSceneContext();
  Ref<ScriptInstance> GetEntityScriptInstance(const UUID &entityID,
                                              const UUID &scriptID);

  Capybara::CapyObject::Instance *GetManagedInstance(UUID uuid);

  const FieldMap &GetInitializedFields(const UUID &entityID,
                                       const UUID &scriptID) const;

  std::unordered_map<UUID, Ref<ScriptClass>> &GetScriptClasses();
  Ref<ScriptClass> GetScriptClass(const char *className);
  ScriptFieldMap &GetScriptFieldMap(Entity entity);
  ScriptFieldMap &GetScriptFieldMap(UUID entity);

  // keepEdits: not over a script the destination itself edited (its PrefabDirty): prefab to
  // instance. Without: every value (an instance applied to its prefab).
  void CopyScriptFields(Entity src, Entity dst, bool keepEdits = true);
  // Replaces dst's field values for one script with src's (same ScriptID, as prefab instances keep).
  void CopyScriptFieldsFor(Entity src, Entity dst, UUID scriptID);

  static ScriptEngine &GetMutable() { return *s_Instance; }
  static bool Exists() { return s_Instance != nullptr; } // (tools and tests run without one)
  // The script core library scripts compile and link against: the one this engine build made.
  static std::filesystem::path ScriptCoreLibrary();

  // A shipped game: scripts already built. Init loads `scripts` (linked against `scriptCore`)
  // as they are, with no compiler, sources or file watcher; `scriptCoreHeaders` is where the
  // script core's own type names are read from (so they aren't taken for scripts). `layouts`:
  // the scripts' classes, read when they were built (Capybara's layouts file), for a platform
  // that can't read them from the library (Android); empty: read from it. A library given by
  // bare name ("libCatScriptCore.so") is found by the system, in the app's own library folder.
  static void UsePrebuilt(const std::filesystem::path &scriptCore, const std::filesystem::path &scripts,
                          const std::filesystem::path &scriptCoreHeaders, const std::filesystem::path &layouts = {}) {
    s_PrebuiltCore = scriptCore;
    s_PrebuiltScripts = scripts;
    s_PrebuiltHeaders = scriptCoreHeaders;
    s_PrebuiltLayouts = layouts;
  }
  static bool IsPrebuilt() { return !s_PrebuiltCore.empty(); } // (scripts may be empty: a game without any)

  // ---- Edit mode (the editor's script API: OnInspectorGUI, gizmos, OnEditorUpdate...) ----
  // An object of an entity's script while editing, with the inspector's current values pushed in.
  // Null if the class isn't loaded. Dropped when scripts reload or the scene changes.
  Ref<ScriptInstance> GetEditorInstance(Entity entity, const ScriptComponent &script);
  // Copies field values the script changed back to the inspector's values. True if any changed.
  bool PullEditorFields(Entity entity, const ScriptComponent &script, const Ref<ScriptInstance> &instance);
  void ClearEditorInstances();
  // Does the script's class define this method (e.g. "OnDrawGizmos")?
  bool ClassHasMethod(const std::string &className, const std::string &method);

  struct ContextMenuAction {
    std::string Label;  // shown in the component menu
    std::string Method; // CE_ContextMenu_<name>
  };
  const std::vector<ContextMenuAction> &GetContextMenuActions(const std::string &className);

private:
  void CapyInit();
  void CapyShutdown();

  Ref<Capybara::CapyObject> InstantiateClass(const std::string_view &className);
  // reloadLibrary = false: the library was just loaded (Init); only the class table is built.
  void LoadBinaryClasses(bool reloadLibrary = true);

  void OnUpdateEntity(Entity e, float ts);
  void OnFixedUpdateEntity(Entity e, float ts);

  void ExecuteCommandQueue();

private:
  static inline ScriptEngine *s_Instance;
  static inline std::filesystem::path s_PrebuiltCore, s_PrebuiltScripts, s_PrebuiltHeaders, s_PrebuiltLayouts; // (UsePrebuilt)

  std::unordered_set<std::string> m_EngineTypeNames;
  std::unordered_map<std::string, std::vector<UICallableMethod>> m_CallableMethodCache; // per class, until reload

  std::vector<std::function<void()>> m_CommandQueue;
  std::mutex m_CommandQueueMutex;

private:
  friend class ScriptGlue;
  friend class Application;
  friend class Scene;
  friend class SceneSerializer;
  friend class SceneHierarchyPanel;
  friend class ScriptInstance;
};

} // namespace CatEngine
