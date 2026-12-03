#pragma once

#include <iostream>
#include <memory>
#include <utility>
#include <algorithm>
#include <functional>
#include <filesystem>

#include <string>
#include <string.h>
#include <sstream>
#include <array>
#include <vector>
#include <unordered_map>
#include <unordered_set>

#include "CatScriptCore/Scene/Component/Object.h"
#include "CatScriptCore/Scene/Component/AllComponents.h" // (every component, and Object::GetComponent for each)

#include "CatScriptCore/Scene/Component/Rigidbody2D.h"
#include "CatScriptCore/Scene/Component/Rigidbody3D.h"
#include "CatScriptCore/Physics/Physics.h"
#include "CatScriptCore/Scene/Component/SpriteRenderer.h"
#include "CatScriptCore/Scene/Component/Transform.h"
#include "CatScriptCore/Scene/Component/Tag.h"
#include "CatScriptCore/Scene/Component/Layer.h"
#include "CatScriptCore/Scene/Component/CircleRenderer.h"
#include "CatScriptCore/Scene/Component/UIComponents.h"

#include "CatScriptCore/Scene/Commands.h"
#include "CatScriptCore/Scene/SceneManager.h"
#include "CatScriptCore/Core/Application.h"
#include "CatScriptCore/Core/Network.h"
#include "CatScriptCore/Core/Database.h"
#include "CatScriptCore/Core/Audio.h"
#include "CatScriptCore/Core/Version.h"
#include "CatScriptCore/Core/Graphics.h"
#include "CatScriptCore/Core/Draw.h"
#include "CatScriptCore/Core/UIPointer.h"
#include "CatScriptCore/Asset/AudioClip.h"
#include "CatScriptCore/Asset/AnimationAssets.h"
#include "CatScriptCore/Scene/Editor/Console.h"

#include "CatScriptCore/Input/Input.h"

#include "CatScriptCore/Editor/Editor.h"

#include "CatScriptCore/Scripting/Required.h"

// Scripts written before the script core moved from CatRuntime to CatEngine keep compiling:
// `using namespace CatRuntime;` and `namespace CatRuntime { class X : public Object {...}; }`
// both still find everything. (A namespace alias would not allow the second.) New scripts
// should use CatEngine.
namespace CatRuntime {
using namespace ::CatEngine;
}
