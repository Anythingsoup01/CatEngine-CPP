#pragma once

#include <CatScriptCore/ScriptInclude.h>

using namespace CatRuntime;


class CollectableItem : public Object {
public:
  void Start();

  void OnTriggerEnter(Object other);
  void OnTriggerExit(Object other);
public:
  float m_HealthModification = 100.0f;
};
