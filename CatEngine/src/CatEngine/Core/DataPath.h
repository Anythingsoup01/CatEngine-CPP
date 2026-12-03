#pragma once

#include <filesystem>

namespace CatEngine {

// Where a game keeps what it writes and reads back between runs (saves, databases, XR anchors):
// <data home>/CatEngine/<game>/ on the desktop ($XDG_DATA_HOME, else ~/.local/share), the app's
// own storage on Android. A dedicated server's config can name another (DataFolder), so a
// server's database sits beside its config. Made when asked for; empty if there's nowhere.
std::filesystem::path GetDataPath();
// Another folder from now on (empty: the usual one again).
void SetDataPathOverride(const std::filesystem::path &folder);

} // namespace CatEngine
