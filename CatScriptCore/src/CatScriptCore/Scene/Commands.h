#pragma once

#include "CatScriptCore/Asset/Prefab.h"
#include "CatScriptCore/Scene/Component/Object.h"
#include "CatScriptCore/InternalCalls/InternalCalls.h"

#include <typeinfo>
#include <vector>

namespace CatEngine {

class Scene {
public:
  static Object Instantiate(const Prefab &prefab);
  static void Destroy(const Object &object);

  // Every object in the scene that has script T (in play mode, or while editing).
  template <typename T> static std::vector<Object> FindObjectsWithScript() {
    std::vector<Object> objects;
    if (!Scene_FindObjectsWithScript)
      return objects;
    const char *name = typeid(T).name();
    std::vector<uint64_t> ids(16);
    int32_t count = Scene_FindObjectsWithScript(name, ids.data(), (int32_t)ids.size());
    if (count > (int32_t)ids.size()) {
      ids.resize(count);
      count = Scene_FindObjectsWithScript(name, ids.data(), (int32_t)ids.size());
    }
    for (int32_t i = 0; i < count && i < (int32_t)ids.size(); ++i)
      objects.emplace_back(ids[i]);
    return objects;
  }
};

}
