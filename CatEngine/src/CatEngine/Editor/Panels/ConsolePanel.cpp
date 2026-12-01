#include "cepch.h" // IWYU pragma: keep

#include "ConsolePanel.h"
#include "CatEngine/Editor/ImGui/CEImGui.h"

#include <imgui.h>
#include <imgui_internal.h>

namespace CatEngine {

namespace {
// "Clear on Play" persists in imgui.ini as [CatConsole][Settings] ClearOnPlay=1.
bool *s_ClearOnPlaySetting = nullptr;
bool s_ClearOnPlayLoaded = false, s_ClearOnPlayValue = false;

void RegisterConsoleSettings() {
  CE_PROFILE_FUNCTION();
  static bool registered = false;
  if (registered || !ImGui::GetCurrentContext())
    return;
  registered = true;
  ImGuiSettingsHandler h;
  h.TypeName = "CatConsole";
  h.TypeHash = ImHashStr("CatConsole");
  h.ReadOpenFn = [](ImGuiContext *, ImGuiSettingsHandler *, const char *) -> void * { return (void *)1; };
  h.ReadLineFn = [](ImGuiContext *, ImGuiSettingsHandler *, void *, const char *line) {
    int v;
    if (std::sscanf(line, "ClearOnPlay=%d", &v) == 1) {
      s_ClearOnPlayLoaded = true;
      s_ClearOnPlayValue = v != 0;
    }
  };
  h.WriteAllFn = [](ImGuiContext *, ImGuiSettingsHandler *handler, ImGuiTextBuffer *buf) {
    if (s_ClearOnPlaySetting)
      buf->appendf("[%s][Settings]\nClearOnPlay=%d\n\n", handler->TypeName, *s_ClearOnPlaySetting ? 1 : 0);
  };
  ImGui::AddSettingsHandler(&h);
}
} // namespace

ConsolePanel::ConsolePanel() {
  CE_PROFILE_FUNCTION();
  RegisterConsoleSettings(); // before imgui.ini is read on the first frame
  s_ClearOnPlaySetting = &m_ClearOnPlay;
}

ConsolePanel::ConsolePanel(const Ref<Scene> &context) : ConsolePanel() { CE_PROFILE_FUNCTION(); m_Context = context; }

void ConsolePanel::Clear() {
  CE_PROFILE_FUNCTION();
  m_ConsoleBuffer.clear();
  m_TraceBuffer.clear();
  m_LogBuffer.clear();
  m_WarningBuffer.clear();
  m_ErrorBuffer.clear();
  m_CriticalBuffer.clear();
  Diagnostics::Clear(); // the status bar shows what the console holds
}

static std::vector<const char *> s_LogLevels = {"All",     "Trace", "Log",
                                                "Warning", "Error", "Critical"};

void ConsolePanel::OnImGuiRender(bool &isOpen) {
  CE_PROFILE_FUNCTION();
  if (ImGui::Begin("Console", &isOpen)) {
    if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows)) {
      // Middle-click focuses. Not the wheel: FocusWindow closes open popups, so scrolling
      // a panel would close any combo open in it (the viewport now releases the mouse itself).
      if (ImGui::IsMouseClicked(ImGuiMouseButton_Middle))
        ImGui::FocusWindow(ImGui::GetCurrentWindow());
    }

    // imgui.ini was read on the first frame; pick up the saved toggle once.
    if (s_ClearOnPlayLoaded) {
      m_ClearOnPlay = s_ClearOnPlayValue;
      s_ClearOnPlayLoaded = false;
    }

    // Toolbar: Clear, Clear on Play, then the level filter filling the rest.
    if (ImGui::Button("Clear"))
      Clear();
    ImGui::SameLine();
    if (ImGui::Checkbox("Clear on Play", &m_ClearOnPlay))
      ImGui::MarkIniSettingsDirty();
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Clear the console whenever play mode starts");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(std::max(120.0f, ImGui::GetContentRegionAvail().x));
    ImGui::Combo("##LogLevel", &m_LogLevel, s_LogLevels.data(), (int)s_LogLevels.size());

    // The status bar now lives under the whole editor, so the log takes all the height.
    ImVec2 contentRegionSize = ImVec2(0, 0);

    ImGui::PushStyleColor(ImGuiCol_ChildBg, EditorTheme::Field);
    if (ImGui::BeginChild("ConsoleLogRegion", contentRegionSize, true,
                          ImGuiWindowFlags_HorizontalScrollbar)) {

      // Lambda to render a buffer line-by-line with dynamic prefix coloring
      auto RenderParsedBuffer = [](const std::string &buffer) {
        std::stringstream ss(buffer);
        std::string line;
        while (std::getline(ss, line)) {
          if (line.empty())
            continue;

          if (line.rfind("[TRACE]:", 0) == 0) {
            ImGui::PushStyleColor(ImGuiCol_Text,
                                  EditorTheme::Success); // Green
            ImGui::TextUnformatted(line.c_str());
            ImGui::PopStyleColor();
          } else if (line.rfind("[LOG]:", 0) == 0) {
            ImGui::PushStyleColor(ImGuiCol_Text,
                                  EditorTheme::Text); // White
            ImGui::TextUnformatted(line.c_str());
            ImGui::PopStyleColor();
          } else if (line.rfind("[WARNING]:", 0) == 0) {
            ImGui::PushStyleColor(ImGuiCol_Text,
                                  EditorTheme::Warning); // Yellow
            ImGui::TextUnformatted(line.c_str());
            ImGui::PopStyleColor();
          } else if (line.rfind("[ERROR]:", 0) == 0) {
            ImGui::PushStyleColor(ImGuiCol_Text,
                                  EditorTheme::Error); // Red
            ImGui::TextUnformatted(line.c_str());
            ImGui::PopStyleColor();
          } else if (line.rfind("[CHECK]:", 0) == 0) {
            ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::Error);
            ImGui::TextUnformatted(line.c_str());
            ImGui::PopStyleColor();
          } else if (line.rfind("[CRITICAL]:", 0) == 0) {
            ImGui::PushStyleColor(
                ImGuiCol_Text, EditorTheme::Critical); // Dark red text
            ImGui::TextUnformatted(line.c_str());
            ImGui::PopStyleColor();
          } else {
            ImGui::TextUnformatted(line.c_str());
          }
        }
      };

      // Lambda for rendering a single-color buffer block efficiently
      auto RenderSolidBuffer = [](const std::string &buffer, ImVec4 color) {
        ImGui::PushStyleColor(ImGuiCol_Text, color);
        ImGui::TextUnformatted(buffer.c_str());
        ImGui::PopStyleColor();
      };

      // 3. Render based on selected log level
      switch (m_LogLevel) {
      case 0: // All (Parses mixed logs)
        RenderParsedBuffer(m_ConsoleBuffer);
        break;
      case 1: // Trace (Green)
        RenderSolidBuffer(m_TraceBuffer, EditorTheme::Success);
        break;
      case 2: // Log (White)
        RenderSolidBuffer(m_LogBuffer, EditorTheme::Text);
        break;
      case 3: // Warning (Yellow)
        RenderSolidBuffer(m_WarningBuffer, EditorTheme::Warning);
        break;
      case 4: // Error (and failed checks)
        RenderParsedBuffer(m_ErrorBuffer);
        break;
      case 5: // Critical (Dark Red text with Red background)
        RenderParsedBuffer(m_CriticalBuffer);
        break;
      default:
        RenderParsedBuffer(m_ConsoleBuffer);
        break;
      }
      static bool autoScroll = true;
      if (ImGui::GetScrollY() < ImGui::GetScrollMaxY()) {
        autoScroll = false;
      }
      if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) {
        autoScroll = true;
      }

      // 2. If auto-scroll is active, force the scroll position to the bottom of the window
      if (autoScroll) {
        ImGui::SetScrollHereY(1.0f);
      }

    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
  }
  ImGui::End();
}

// Every line also goes to the status bar, which shows the latest one and counts them.
void ConsolePanel::WriteTrace(const std::string &trace) {
  CE_PROFILE_FUNCTION();
  std::string formatted = "[TRACE]: " + trace + "\n";
  m_ConsoleBuffer.append(formatted);
  m_TraceBuffer.append(formatted);
  Diagnostics::Post(DiagnosticLevel::Trace, trace);
}

void ConsolePanel::WriteLog(const std::string &log) {
  CE_PROFILE_FUNCTION();
  std::string formatted = "[LOG]: " + log + "\n";
  m_ConsoleBuffer.append(formatted);
  m_LogBuffer.append(formatted);
  Diagnostics::Post(DiagnosticLevel::Info, log);
}

void ConsolePanel::WriteWarning(const std::string &warning) {
  CE_PROFILE_FUNCTION();
  std::string formatted = "[WARNING]: " + warning + "\n";
  m_ConsoleBuffer.append(formatted);
  m_WarningBuffer.append(formatted);
  Diagnostics::Post(DiagnosticLevel::Warning, warning);
}

void ConsolePanel::WriteError(const std::string &error) {
  CE_PROFILE_FUNCTION();
  std::string formatted = "[ERROR]: " + error + "\n";
  m_ConsoleBuffer.append(formatted);
  m_ErrorBuffer.append(formatted);
  Diagnostics::Post(DiagnosticLevel::Error, error);
}

void ConsolePanel::WriteCritical(const std::string &critical) {
  CE_PROFILE_FUNCTION();
  std::string formatted = "[CRITICAL]: " + critical + "\n";
  m_ConsoleBuffer.append(formatted);
  m_CriticalBuffer.append(formatted);
  Diagnostics::Post(DiagnosticLevel::Error, critical);
}

void ConsolePanel::WriteCheck(const std::string &check) {
  CE_PROFILE_FUNCTION();
  std::string formatted = "[CHECK]: " + check + "\n";
  m_ConsoleBuffer.append(formatted);
  m_ErrorBuffer.append(formatted); // shows under the Error filter too
  Diagnostics::Post(DiagnosticLevel::Check, check);
}

} // namespace CatEngine
