#pragma once

#include <optional>
#include <string>

#include "CatEngine/Layer/Layer.h"

namespace CatEngine {

class ImGuiLayer : public Layer {
public:
  // ImGui settings (a saved layout's) to load as the next frame starts.
  static void QueueIniLoad(std::string ini) { s_PendingIni = std::move(ini); }


  ImGuiLayer();
  ~ImGuiLayer() = default;

  virtual void OnAttach() override;
  virtual void OnDetach() override;
  virtual void OnUpdate(Time deltaTime) override;
  virtual void OnImGuiDraw() override {};
  virtual void OnEvent(Event &event) override;

  virtual void NewSampleScene(const std::filesystem::path &loadPath) override {}
  virtual void NewEmptyScene(const std::filesystem::path &loadPath) override {}

  virtual void RequestSceneChange(std::function<void()> action) override {};


  virtual void OpenScene(const AssetHandle &handle) override {}

  virtual void OpenPreviousScene() override {}


  void Begin();
  void End();

  bool BlockKeyboardEvents(bool block) {
    m_BlockKeyboardEvents = block;
    return block;
  }
  bool BlockMouseEvents(bool block) {
    m_BlockMouseEvents = block;
    return block;
  }
  void SetDarkThemeColors();
  void SetDefaultEditorStyle();
  void LoadEditorFont();

  static constexpr float kEditorFontSize = 16.0f; // pixels

private:
  static inline std::optional<std::string> s_PendingIni;
  bool m_BlockKeyboardEvents = true;
  bool m_BlockMouseEvents = true;
  float m_Time = 0.0;
};

} // namespace CatEngine
