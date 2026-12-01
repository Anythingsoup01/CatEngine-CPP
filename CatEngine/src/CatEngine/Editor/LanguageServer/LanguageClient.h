#pragma once

#include "CodeTypes.h"
#include "LanguageServerProcess.h"

#include <nlohmann/json.hpp>

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>
#include <unordered_map>

namespace CatEngine {

using Json = nlohmann::json;

// ---------------------------------------------------------------------------------------------
// A Language Server Protocol client for one running server.
//
// Messages are read on a background thread and handled on the main thread by Poll() (called
// once a frame by LanguageServers::Poll), so every callback runs on the main thread. Requests
// and document changes made before the server has answered `initialize` are queued and sent
// once it has.
//
// Documents are synced in full on every change (any server accepts that). The client keeps the
// text it last sent for each document so it can convert positions: the editor works in UTF-8
// byte columns, LSP in UTF-16 ones.
// ---------------------------------------------------------------------------------------------
class LanguageClient {
public:
  struct Config {
    std::string Name;                    // "clangd"
    std::filesystem::path Executable;
    std::vector<std::string> Args;
    std::filesystem::path RootDirectory; // workspace root (and working directory); may be empty
  };

  enum class State { Starting, Ready, Stopped };

  explicit LanguageClient(Config config);
  ~LanguageClient(); // shuts the server down

  bool Start();
  void Stop();
  void Poll();

  State GetState() const { return m_State; }
  bool IsReady() const { return m_State == State::Ready; }
  bool IsAlive() const { return m_State != State::Stopped; }
  const std::string &GetError() const { return m_Error; } // why it stopped
  const Config &GetConfig() const { return m_Config; }
  const Json &GetCapabilities() const { return m_Capabilities; }
  bool HasCapability(const char *name) const;
  std::vector<std::string> GetCompletionTriggers() const;

  // ---- Requests ----
  // The handler gets the result (null on error, with the error's message). It is dropped,
  // never called, if the request is cancelled or the server stops.
  using ResponseHandler = std::function<void(const Json &result, const std::string &error)>;
  int64_t Request(const std::string &method, Json params, ResponseHandler handler);
  void Cancel(int64_t id);
  void Notify(const std::string &method, Json params);

  // ---- Documents ----
  void OpenDocument(const std::string &uri, const std::string &languageId, const std::string &text);
  void ChangeDocument(const std::string &uri, const std::string &text);
  void SaveDocument(const std::string &uri);
  void CloseDocument(const std::string &uri);
  bool IsDocumentOpen(const std::string &uri) const { return m_Documents.contains(uri); }

  // Diagnostics the server published for a document, and a counter that moves when they change.
  const std::vector<CodeDiagnostic> &GetDiagnostics(const std::string &uri) const;
  uint64_t GetDiagnosticsVersion() const { return m_DiagnosticsVersion; }

  // ---- Positions (in a document the client has open) ----
  Json ToLsp(const std::string &uri, const TextPosition &position) const;
  TextPosition FromLsp(const std::string &uri, const Json &position) const;
  TextRange RangeFromLsp(const std::string &uri, const Json &range) const;
  // Location | Location[] | LocationLink[] -> locations (converted if the document is open here,
  // otherwise from the file on disk).
  std::vector<CodeLocation> LocationsFromLsp(const Json &result) const;

private:
  void ReaderThread();
  void Send(const Json &message);
  void SendNow(const Json &message);
  void Dispatch(Json &message);
  void HandleServerRequest(const Json &message);
  void Fail(const std::string &why);

  struct Document {
    std::string LanguageId;
    std::string Text;
    std::vector<size_t> LineStarts;
    int Version = 1;
    void SetText(std::string text);
    std::string_view Line(int line) const;
  };
  const Document *FindDocument(const std::string &uri) const;

private:
  Config m_Config;
  LanguageServerProcess m_Process;
  std::thread m_Reader;
  std::atomic<bool> m_ReaderDone = false;

  std::mutex m_InboxMutex;
  std::vector<Json> m_Inbox;

  State m_State = State::Stopped;
  std::string m_Error;
  Json m_Capabilities = Json::object();
  std::vector<Json> m_Outbox; // queued until initialized
  int64_t m_NextID = 1;
  int64_t m_InitializeID = 0;
  std::unordered_map<int64_t, ResponseHandler> m_Handlers;

  std::unordered_map<std::string, Document> m_Documents;
  std::unordered_map<std::string, std::vector<CodeDiagnostic>> m_Diagnostics;
  uint64_t m_DiagnosticsVersion = 0;
};

} // namespace CatEngine
