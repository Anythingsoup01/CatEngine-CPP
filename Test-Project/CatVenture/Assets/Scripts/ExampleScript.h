#pragma once

#include <CatScriptCore/ScriptInclude.h>

using namespace CatEngine;

// A public script: offered in Add Component > Scripts.
public(class ExampleScript : public Object) {
  // Shown in the inspector and saved with the scene.
  public(float) MoveSpeed = 5.0f;
  public(std::string) DisplayName = "Example";
  public(bool) Bounce = true;

  // Inspector settings for them.
  CE_FIELD(MoveSpeed, Editor::Range(0, 20), Editor::Tooltip("Units per second"));
  CE_FIELD(DisplayName, Editor::MaxLength(24));

  // Not shown or saved (the inspector's debug view lists them).
  private(float) m_Time = 0.0f;
  private(int) m_Direction = 1;
  private(Vector2) m_StartPosition = Vector2(0, 0);

public:
  void OnStart();
  void OnUpdate(float ts);
};
