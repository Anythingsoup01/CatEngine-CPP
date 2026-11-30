#include "PrefabSpawner.h"

// The prefab and name of the spawner last inspected or used, for the Spawn Again menu item
// (which has no spawner of its own to read them from).
static Prefab s_LastPrefab;
static std::string s_LastName;

void PrefabSpawner::OnInspectorGUI() {
  if (!m_Prefab) {
    Editor::HelpBox("Drag a prefab into the Prefab field to spawn it.", Editor::MessageType::Warning);
    return;
  }
  if (m_SpawnName.empty())
    Editor::HelpBox("No name set: the copy keeps the prefab's own name.");

  // What Tools > Prefab Spawner > Spawn Again uses.
  s_LastPrefab = m_Prefab;
  s_LastName = m_SpawnName;

  Editor::Spacing(4.0f);
  if (Editor::Button("Spawn at Center"))
    Spawn();
}

void PrefabSpawner::OnDrawGizmosSelected() {
  if (!m_Prefab)
    return;
  // A marker at the centre of the scene, where Spawn puts the copy.
  const Vector3 centre(0.0f, 0.0f, 0.0f);
  Gizmos::SetColor(Vector4(0.35f, 0.8f, 1.0f, 1.0f));
  Gizmos::DrawWireCircle(centre, 0.5f);
  Gizmos::DrawLine(Vector3(-0.75f, 0.0f, 0.0f), Vector3(0.75f, 0.0f, 0.0f));
  Gizmos::DrawLine(Vector3(0.0f, -0.75f, 0.0f), Vector3(0.0f, 0.75f, 0.0f));
  Gizmos::DrawLabel(Vector3(0.0f, 0.9f, 0.0f), m_SpawnName.empty() ? "Spawn point" : m_SpawnName);
}

// Places a copy of `prefab` at `position` (the scene's centre unless given), named `name`, and
// selects it.
static void SpawnAt(const Prefab &prefab, const std::string &name, const Vector3 &position = Vector3(0, 0, 0)) {
  if (!prefab) {
    Console::Warning("PrefabSpawner: set a prefab to spawn first");
    return;
  }

  // One undo step, named after what it did.
  Editor::Undo::Record("Spawn " + (name.empty() ? std::string("Prefab") : name));

  Object spawned = Scene::Instantiate(prefab);
  if (!spawned)
    return; // Instantiate already reported why

  if (!name.empty())
    spawned.SetName(name);
  spawned.transform().position() = position;

  Editor::Selection::Set(spawned);
  Console::Log("Spawned {} at {}", spawned, position);
}

void PrefabSpawner::Spawn() {
  s_LastPrefab = m_Prefab;
  s_LastName = m_SpawnName;
  SpawnAt(m_Prefab, m_SpawnName);
}

// Tools > Prefab Spawner > Spawn Again (Ctrl+Shift+P): another copy of the last spawner's prefab,
// without selecting the spawner first. With the cursor over the scene view (the usual case for
// the shortcut) it lands under the cursor; from the menu, at the centre.
static void SpawnAgain() {
  // Nothing remembered (scripts reload when the project opens): use a spawner from the scene,
  // a selected one first.
  if (!s_LastPrefab) {
    std::vector<Object> candidates = Editor::Selection::Get();
    for (const Object &object : Scene::FindObjectsWithScript<PrefabSpawner>())
      candidates.push_back(object);
    for (Object &object : candidates) {
      PrefabSpawner *spawner = object.GetScript<PrefabSpawner>();
      if (spawner && spawner->m_Prefab) {
        s_LastPrefab = spawner->m_Prefab;
        s_LastName = spawner->m_SpawnName;
        break;
      }
    }
  }
  if (!s_LastPrefab) {
    Console::Warning("PrefabSpawner: no Prefab Spawner in the scene has a prefab set");
    return;
  }
  Vector3 position(0.0f, 0.0f, 0.0f);
  Editor::SceneView::GetMouseWorldPosition(position);
  SpawnAt(s_LastPrefab, s_LastName, position);
}
CE_MENU_ITEM("Tools/Prefab Spawner/Spawn Again", "Ctrl+Shift+P", SpawnAgain);
