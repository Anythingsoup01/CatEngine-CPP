#pragma once

#include <CatScriptCore/ScriptInclude.h>

using namespace CatRuntime;

class EnemyController : public Object {
public:
  void Start();
  void Update(float ts);
};
