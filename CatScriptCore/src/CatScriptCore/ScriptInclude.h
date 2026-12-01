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

#include "CatScriptCore/Scene/Component/Rigidbody2D.h"
#include "CatScriptCore/Scene/Component/SpriteRenderer.h"
#include "CatScriptCore/Scene/Component/Transform.h"
#include "CatScriptCore/Scene/Component/Tag.h"
#include "CatScriptCore/Scene/Component/Layer.h"
#include "CatScriptCore/Scene/Component/CircleRenderer.h"
#include "CatScriptCore/Scene/Component/UIComponents.h"

#include "CatScriptCore/Scene/Commands.h"
#include "CatScriptCore/Scene/Editor/Console.h"

#include "CatScriptCore/Input/Input.h"

#include "CatScriptCore/Editor/Editor.h"

// C#-style access marks, read by Capybara: public(class X : public Object) { ... };,
// private(float) m_Speed = 1.0f; ... Last, after every standard header this file includes
// (they reuse keywords as macro names). Capybara/Script/CapyAccess.h has the details.
#include "../../../vendor/Capybara/Capybara/src/Capybara/Script/CapyAccess.h"
