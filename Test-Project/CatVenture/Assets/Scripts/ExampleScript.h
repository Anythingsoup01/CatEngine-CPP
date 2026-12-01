#pragma once

#include <CatScriptCore/ScriptInclude.h>

using namespace CatEngine;

class ExampleScript : public Object {
public:
  void OnStart();
  void OnUpdate(float ts);

  // Public fields: shown in the inspector and saved with the scene.
  float MoveSpeed = 5.0f;
  std::string DisplayName = "Example";
  bool Bounce = true;

  // Inspector settings for them.
  CE_FIELD(MoveSpeed, Editor::Range(0, 20), Editor::Tooltip("Units per second"));
  CE_FIELD(DisplayName, Editor::MaxLength(24));

private:
  // Private fields: not shown or saved (the inspector's debug view lists them).
  float m_Time = 0.0f;
  int m_Direction = 1;
  Vector2 m_StartPosition = Vector2(0, 0);
};
