#include "FileDialog.h"

#ifdef CE_NO_FILE_DIALOGS
// Nowhere to show one (Android): every dialog is cancelled.
namespace CatEngine {
std::string FileDialog::OpenFile(const std::initializer_list<FilterElements> &) { return {}; }
std::string FileDialog::SaveFile(const std::initializer_list<FilterElements> &) { return {}; }
std::string FileDialog::PickFolder(const std::string &) { return {}; }
} // namespace CatEngine
#else

#include <GLFW/glfw3.h>

#include <nfd.hpp>
#include <nfd_glfw3.h>

namespace CatEngine {

std::string FileDialog::OpenFile(const std::initializer_list<FilterElements> &filters) {
  CE_PROFILE_FUNCTION();
  NFD::Guard nfdGaurd;

  NFD::UniquePath outPath;

  std::vector<nfdfilteritem_t> nfdFilters;
  for (auto &[name, spec] : filters) {
    nfdFilters.push_back({name, spec});
  }

  nfdresult_t result =
      NFD::OpenDialog(outPath, nfdFilters.data(), nfdFilters.size());
  if (result == NFD_OKAY) {
    return (const char *)outPath.get();
  } else if (result == NFD_CANCEL) {
    return "";
  } else {
    CE_API_ERROR("Failed to open file at {}", (const char *)outPath.get());
    return "";
  }
}

std::string FileDialog::SaveFile(const std::initializer_list<FilterElements> &filters) {
  CE_PROFILE_FUNCTION();
  NFD::Guard nfdGaurd;

  NFD::UniquePath outPath;

  std::vector<nfdfilteritem_t> nfdFilters;
  for (auto &[name, spec] : filters) {
    nfdFilters.push_back({name, spec});
  }

  nfdresult_t result =
      NFD::SaveDialog(outPath, nfdFilters.data(), nfdFilters.size());
  if (result == NFD_OKAY) {
    return (const char *)outPath.get();
  } else if (result == NFD_CANCEL) {
    return "";
  } else {
    CE_API_ERROR("Failed to save file at {}", (const char *)outPath.get());
    return "";
  }
}

std::string FileDialog::PickFolder(const std::string &start) {
  CE_PROFILE_FUNCTION();
  NFD::Guard nfdGuard;
  NFD::UniquePath outPath;
  const nfdresult_t result = NFD::PickFolder(outPath, start.empty() ? nullptr : start.c_str());
  if (result == NFD_OKAY)
    return (const char *)outPath.get();
  if (result != NFD_CANCEL)
    CE_API_ERROR("Couldn't pick a folder: {}", NFD::GetError() ? NFD::GetError() : "unknown error");
  return "";
}

} // namespace CatEngine
#endif
