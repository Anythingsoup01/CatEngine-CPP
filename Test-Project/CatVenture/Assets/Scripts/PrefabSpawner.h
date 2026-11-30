#pragma once

#include <CatScriptCore/ScriptInclude.h>

using namespace CatEngine;

// An editor tool: put it on any object, drag a prefab into "Prefab", type a name, and press
// "Spawn at Centre" (or use the component's ... menu). A copy of the prefab is placed at the
// centre of the scene (the origin) under that name, selected, and the spawn can be undone
// with Ctrl+Z.
class PrefabSpawner : public Object {
public:
  CE_FIELD(m_Prefab, Editor::Tooltip("The prefab to place (drag one in from the Asset Browser)"));
  CE_FIELD(m_SpawnName, Editor::DisplayName("Name"), Editor::Tooltip("What the new object is called"));
  CE_CONTEXT_MENU(Spawn, "Spawn at Center");

  // Under the fields in the inspector.
  void OnInspectorGUI();
  // While selected: where the copy will appear.
  void OnDrawGizmosSelected();

  void Spawn();

  Prefab m_Prefab;
  std::string m_SpawnName = "Spawned Prefab";
};
