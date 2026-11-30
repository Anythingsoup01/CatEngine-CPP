#pragma once

// TODO We need platform detection for some of these to be included
#include "CatEngine/Core/PlatformDetection.h"


#ifdef CE_PLATFORM_WINDOWS
#ifndef NOMINMAX
// See github.com/skypjack/entt/wiki/Frequently-Asked-Questions#warning-c4003-the-min-the-max-and-the-macro
#define NOMINMAX
#endif
#endif

#ifdef CE_PLATFORM_LINUX

#include <signal.h> // IWYU pragma: keep

#endif 

#include <iostream> // IWYU pragma: keep
#include <memory> // IWYU pragma: keep
#include <utility> // IWYU pragma: keep
#include <algorithm> // IWYU pragma: keep
#include <functional> // IWYU pragma: keep
#include <filesystem> // IWYU pragma: keep

#include <string> // IWYU pragma: keep
#include <sstream> // IWYU pragma: keep
#include <array> // IWYU pragma: keep
#include <vector> // IWYU pragma: keep
#include <unordered_map> // IWYU pragma: keep
#include <unordered_set> // IWYU pragma: keep
#include <string_view> // IWYU pragma: keep
#include <optional> // IWYU pragma: keep
#include <regex> // IWYU pragma: keep
#include <random> // IWYU pragma: keep
#include <fstream> // IWYU pragma: keep
#include <iomanip> // IWYU pragma: keep

// Threads and time
#include <chrono> // IWYU pragma: keep
#include <mutex> // IWYU pragma: keep
#include <thread> // IWYU pragma: keep

// C library
#include <cmath> // IWYU pragma: keep
#include <cstddef> // IWYU pragma: keep
#include <cstdint> // IWYU pragma: keep
#include <cstdio> // IWYU pragma: keep
#include <cstring> // IWYU pragma: keep

// Every standard header the engine and editor use lives here, nowhere else: the precompiled
// header is force-included into every CatEngine and CatEditor source file. (CatScriptCore is
// the exception: scripts compile without this header, so it keeps its own includes.)

#include "CatEngine/Core/Core.h" // IWYU pragma: keep
#include "CatEngine/Core/Log.h" // IWYU pragma: keep
#include "CatEngine/Core/Buffer.h" // IWYU pragma: keep
#ifndef CE_SCRIPT_COMPILATION
#include "CatEngine/Core/Utils.h" // IWYU pragma: keep
#include "CatEngine/Debug/Instrumentor.h" // IWYU pragma: keep
#endif

#ifdef CE_PLATFORM_WINDOWS
#include <Windows.h> // IWYU pragma: keep
#endif
