#pragma once

#include "CatEngine/Editor/EditorPanel.h"

#include <string>
#include <vector>

namespace CatEngine {

// Window > Package Manager: what the project uses and what the package index offers.
// Install, update and remove; add from a Git URL or a folder; restore what Packages.yaml lists.
class PackageManagerPanel : public EditorPanel {
public:
  void OnImGuiRender(bool &isOpen) override;

private:
  void DrawList();
  void DrawDetails();
  void DrawAddPopups();

  enum class Tab { Project, Repository } m_Tab = Tab::Project;
  std::string m_Search;
  std::string m_Selected; // a package name
  bool m_RequestedIndex = false;
  std::string m_GitURL, m_GitRef, m_GitPath;
  std::string m_IndexURL;
  std::vector<std::string> m_Log; // the latest results, newest last
};

} // namespace CatEngine
