#pragma once

#include <CatScriptCore/ScriptInclude.h>

using namespace CatEngine;

class GenericScript : public Object {
public:
  // Fires once per runtime
  void OnStart();

  // Fires every frame
  void OnUpdate(float ts);
};

