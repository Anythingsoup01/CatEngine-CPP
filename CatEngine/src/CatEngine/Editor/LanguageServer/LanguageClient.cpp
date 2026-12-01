#include "cepch.h" // IWYU pragma: keep

#include "LanguageClient.h"

#include <fstream>
#include <sstream>

#if defined(__unix__) || defined(__APPLE__)
#include <unistd.h>
#endif

namespace CatEngine {

// ---- URIs ------------------------------------------------------------------------------------

std::string PathToUri(const std::filesystem::path &path) {
  CE_PROFILE_FUNCTION();
  const std::string s = std::filesystem::absolute(path).lexically_normal().generic_string();
  std::string out = "file://";
  if (s.empty() || s[0] != '/')
    out += '/'; // Windows: file:///C:/...
  static const char *kHex = "0123456789ABCDEF";
  for (unsigned char c : s) {
    if (std::isalnum(c) || c == '/' || c == '-' || c == '_' || c == '.' || c == '~' || c == ':') {
      out += (char)c;
    } else {
      out += '%';
      out += kHex[c >> 4];
      out += kHex[c & 15];
    }
  }
  return out;
}

std::filesystem::path UriToPath(const std::string &uri) {
  CE_PROFILE_FUNCTION();
  constexpr std::string_view kPrefix = "file://";
  if (!uri.starts_with(kPrefix))
    return {};
  std::string s;
  for (size_t i = kPrefix.size(); i < uri.size(); ++i) {
    if (uri[i] == '%' && i + 2 < uri.size()) {
      s += (char)std::stoi(uri.substr(i + 1, 2), nullptr, 16);
      i += 2;
    } else {
      s += uri[i];
    }
  }
  if (s.size() > 2 && s[0] == '/' && s[2] == ':')
    s.erase(0, 1); // /C:/... -> C:/...
  return std::filesystem::path(s);
}

// ---- Columns: UTF-8 bytes <-> UTF-16 units ---------------------------------------------------

namespace {

int Utf8ToUtf16Column(std::string_view line, int byteColumn) {
  CE_PROFILE_FUNCTION();
  int units = 0;
  for (int i = 0; i < (int)line.size() && i < byteColumn;) {
    const unsigned char c = (unsigned char)line[i];
    const int len = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 1;
    units += len == 4 ? 2 : 1;
    i += len;
  }
  return units;
}

int Utf16ToUtf8Column(std::string_view line, int units) {
  CE_PROFILE_FUNCTION();
  int i = 0;
  while (i < (int)line.size() && units > 0) {
    const unsigned char c = (unsigned char)line[i];
    const int len = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 1;
    units -= len == 4 ? 2 : 1;
    i += len;
  }
  return std::min(i, (int)line.size());
}

} // namespace

void LanguageClient::Document::SetText(std::string text) {
  CE_PROFILE_FUNCTION();
  Text = std::move(text);
  LineStarts.assign(1, 0);
  for (size_t i = 0; i < Text.size(); ++i)
    if (Text[i] == '\n')
      LineStarts.push_back(i + 1);
}

std::string_view LanguageClient::Document::Line(int line) const {
  CE_PROFILE_FUNCTION();
  if (line < 0 || line >= (int)LineStarts.size())
    return {};
  const size_t begin = LineStarts[line];
  size_t end = line + 1 < (int)LineStarts.size() ? LineStarts[line + 1] - 1 : Text.size();
  if (end > begin && Text[end - 1] == '\r')
    --end;
  return std::string_view(Text).substr(begin, end - begin);
}

// ---- Lifetime --------------------------------------------------------------------------------

LanguageClient::LanguageClient(Config config) : m_Config(std::move(config)) { CE_PROFILE_FUNCTION(); }

LanguageClient::~LanguageClient() { CE_PROFILE_FUNCTION(); Stop(); }

bool LanguageClient::Start() {
  CE_PROFILE_FUNCTION();
  std::string error;
  if (!m_Process.Start(m_Config.Executable, m_Config.Args, m_Config.RootDirectory, error)) {
    m_State = State::Stopped;
    m_Error = error;
    return false;
  }
  m_State = State::Starting;
  m_Error.clear();
  m_ReaderDone = false;
  m_Reader = std::thread([this] { ReaderThread(); });

  Json params = {
      {"processId",
#if defined(__unix__) || defined(__APPLE__)
       (int)getpid()
#else
       nullptr
#endif
      },
      {"clientInfo", {{"name", "CatEngine"}}},
      {"rootUri", m_Config.RootDirectory.empty() ? Json(nullptr) : Json(PathToUri(m_Config.RootDirectory))},
      {"capabilities",
       {{"textDocument",
         {{"synchronization", {{"didSave", true}}},
          {"completion",
           {{"completionItem",
             {{"snippetSupport", false},
              {"documentationFormat", {"markdown", "plaintext"}},
              {"labelDetailsSupport", true}}},
            {"contextSupport", true}}},
          {"hover", {{"contentFormat", {"markdown", "plaintext"}}}},
          {"definition", {{"linkSupport", true}}},
          {"formatting", Json::object()},
          {"publishDiagnostics", {{"relatedInformation", false}}}}},
        {"general", {{"positionEncodings", {"utf-16"}}}}}},
  };
  if (!m_Config.RootDirectory.empty())
    params["workspaceFolders"] = Json::array({{{"uri", PathToUri(m_Config.RootDirectory)},
                                               {"name", m_Config.RootDirectory.filename().string()}}});
  m_InitializeID = m_NextID++;
  m_Handlers[m_InitializeID] = [this](const Json &result, const std::string &error) {
    if (!error.empty() || !result.is_object()) {
      Fail("initialize failed: " + (error.empty() ? std::string("no result") : error));
      return;
    }
    m_Capabilities = result.value("capabilities", Json::object());
    m_State = State::Ready;
    SendNow({{"jsonrpc", "2.0"}, {"method", "initialized"}, {"params", Json::object()}});
    for (const Json &queued : m_Outbox)
      SendNow(queued);
    m_Outbox.clear();
  };
  SendNow({{"jsonrpc", "2.0"}, {"id", m_InitializeID}, {"method", "initialize"}, {"params", params}});
  return true;
}

void LanguageClient::Stop() {
  CE_PROFILE_FUNCTION();
  if (m_Reader.joinable()) {
    if (m_State == State::Ready) {
      // Polite: shutdown, exit. Servers that ignore it are killed after a moment.
      SendNow({{"jsonrpc", "2.0"}, {"id", m_NextID++}, {"method", "shutdown"}, {"params", nullptr}});
      SendNow({{"jsonrpc", "2.0"}, {"method", "exit"}, {"params", nullptr}});
    }
    m_Process.CloseIO();
    m_Reader.join();
  }
  m_Process.Terminate(m_State == State::Ready ? 300 : 0);
  m_State = State::Stopped;
  m_Handlers.clear();
  m_Outbox.clear();
}

void LanguageClient::Fail(const std::string &why) {
  CE_PROFILE_FUNCTION();
  CE_API_WARN("Language server {}: {}", m_Config.Name, why);
  m_Error = why;
  m_State = State::Stopped;
  m_Handlers.clear();
  m_Outbox.clear();
  m_Process.CloseIO();
}

// ---- I/O -------------------------------------------------------------------------------------

void LanguageClient::ReaderThread() {
  CE_PROFILE_FUNCTION();
  std::string buffer;
  char chunk[16384];
  while (true) {
    const long n = m_Process.Read(chunk, sizeof(chunk));
    if (n <= 0)
      break;
    buffer.append(chunk, (size_t)n);

    // Frames: headers, blank line, Content-Length bytes of JSON.
    while (true) {
      const size_t headerEnd = buffer.find("\r\n\r\n");
      if (headerEnd == std::string::npos)
        break;
      size_t length = 0;
      bool haveLength = false;
      std::istringstream headers(buffer.substr(0, headerEnd));
      for (std::string line; std::getline(headers, line);) {
        if (!line.empty() && line.back() == '\r')
          line.pop_back();
        const size_t colon = line.find(':');
        if (colon == std::string::npos)
          continue;
        std::string key = line.substr(0, colon);
        for (char &c : key)
          c = (char)std::tolower((unsigned char)c);
        if (key == "content-length") {
          length = std::strtoull(line.c_str() + colon + 1, nullptr, 10);
          haveLength = true;
        }
      }
      if (!haveLength) { // garbage: drop it
        buffer.erase(0, headerEnd + 4);
        continue;
      }
      if (buffer.size() < headerEnd + 4 + length)
        break;
      Json message = Json::parse(buffer.begin() + (std::ptrdiff_t)(headerEnd + 4),
                                 buffer.begin() + (std::ptrdiff_t)(headerEnd + 4 + length), nullptr, false);
      buffer.erase(0, headerEnd + 4 + length);
      if (message.is_discarded())
        continue;
      std::lock_guard lock(m_InboxMutex);
      m_Inbox.push_back(std::move(message));
    }
  }
  m_ReaderDone = true;
}

void LanguageClient::SendNow(const Json &message) {
  CE_PROFILE_FUNCTION();
  const std::string body = message.dump(-1, ' ', false, Json::error_handler_t::replace);
  const std::string frame = "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
  if (!m_Process.Write(frame) && m_State != State::Stopped)
    Fail("the server closed its connection");
}

void LanguageClient::Send(const Json &message) {
  CE_PROFILE_FUNCTION();
  if (m_State == State::Ready)
    SendNow(message);
  else if (m_State == State::Starting)
    m_Outbox.push_back(message);
}

void LanguageClient::Poll() {
  CE_PROFILE_FUNCTION();
  std::vector<Json> inbox;
  {
    std::lock_guard lock(m_InboxMutex);
    inbox.swap(m_Inbox);
  }
  for (Json &message : inbox)
    Dispatch(message);

  if (m_State != State::Stopped && m_ReaderDone) {
    m_Process.IsRunning(); // reap it
    Fail("the server stopped");
  }
}

void LanguageClient::Dispatch(Json &message) {
  CE_PROFILE_FUNCTION();
  const bool hasMethod = message.contains("method");
  const bool hasID = message.contains("id") && !message["id"].is_null();

  if (hasMethod && hasID) {
    HandleServerRequest(message);
    return;
  }
  if (hasMethod) {
    const std::string method = message["method"].get<std::string>();
    if (method == "textDocument/publishDiagnostics") {
      const Json &params = message["params"];
      const std::string uri = params.value("uri", "");
      std::vector<CodeDiagnostic> diagnostics;
      for (const Json &d : params.value("diagnostics", Json::array())) {
        CodeDiagnostic out;
        out.Range = RangeFromLsp(uri, d.value("range", Json::object()));
        out.Severity = (DiagnosticSeverity)std::clamp(d.value("severity", 1), 1, 4);
        out.Message = d.value("message", "");
        out.Source = d.value("source", m_Config.Name);
        diagnostics.push_back(std::move(out));
      }
      m_Diagnostics[uri] = std::move(diagnostics);
      ++m_DiagnosticsVersion;
    } else if (method == "window/showMessage") {
      const Json &params = message["params"];
      if (params.value("type", 4) <= 2)
        CE_API_WARN("{}: {}", m_Config.Name, params.value("message", ""));
    }
    return; // logMessage, progress and the rest: nothing to show
  }
  if (!hasID || !message["id"].is_number_integer())
    return;

  const int64_t id = message["id"].get<int64_t>();
  auto it = m_Handlers.find(id);
  if (it == m_Handlers.end())
    return; // cancelled
  ResponseHandler handler = std::move(it->second);
  m_Handlers.erase(it);
  if (message.contains("error"))
    handler(Json(nullptr), message["error"].value("message", "error"));
  else
    handler(message.value("result", Json(nullptr)), "");
}

void LanguageClient::HandleServerRequest(const Json &message) {
  CE_PROFILE_FUNCTION();
  // Servers ask a few things of the client; answer so they don't wait.
  const std::string method = message["method"].get<std::string>();
  Json result = nullptr;
  if (method == "workspace/configuration") {
    result = Json::array();
    for (size_t i = 0; i < message["params"].value("items", Json::array()).size(); ++i)
      result.push_back(nullptr);
  } else if (method == "workspace/workspaceFolders") {
    result = m_Config.RootDirectory.empty()
                 ? Json(nullptr)
                 : Json::array({{{"uri", PathToUri(m_Config.RootDirectory)},
                                 {"name", m_Config.RootDirectory.filename().string()}}});
  }
  SendNow({{"jsonrpc", "2.0"}, {"id", message["id"]}, {"result", result}});
}

// ---- Requests --------------------------------------------------------------------------------

bool LanguageClient::HasCapability(const char *name) const {
  CE_PROFILE_FUNCTION();
  auto it = m_Capabilities.find(name);
  return it != m_Capabilities.end() && !it->is_null() && !(it->is_boolean() && !it->get<bool>());
}

std::vector<std::string> LanguageClient::GetCompletionTriggers() const {
  CE_PROFILE_FUNCTION();
  std::vector<std::string> out;
  if (auto it = m_Capabilities.find("completionProvider"); it != m_Capabilities.end() && it->is_object())
    for (const Json &t : it->value("triggerCharacters", Json::array()))
      if (t.is_string())
        out.push_back(t.get<std::string>());
  return out;
}

int64_t LanguageClient::Request(const std::string &method, Json params, ResponseHandler handler) {
  CE_PROFILE_FUNCTION();
  if (m_State == State::Stopped)
    return 0;
  const int64_t id = m_NextID++;
  if (handler)
    m_Handlers[id] = std::move(handler);
  Send({{"jsonrpc", "2.0"}, {"id", id}, {"method", method}, {"params", std::move(params)}});
  return id;
}

void LanguageClient::Cancel(int64_t id) {
  CE_PROFILE_FUNCTION();
  if (id == 0 || !m_Handlers.erase(id))
    return;
  Notify("$/cancelRequest", {{"id", id}});
}

void LanguageClient::Notify(const std::string &method, Json params) {
  CE_PROFILE_FUNCTION();
  if (m_State == State::Stopped)
    return;
  Send({{"jsonrpc", "2.0"}, {"method", method}, {"params", std::move(params)}});
}

// ---- Documents -------------------------------------------------------------------------------

void LanguageClient::OpenDocument(const std::string &uri, const std::string &languageId, const std::string &text) {
  CE_PROFILE_FUNCTION();
  if (m_Documents.contains(uri)) {
    ChangeDocument(uri, text);
    return;
  }
  Document &doc = m_Documents[uri];
  doc.LanguageId = languageId;
  doc.SetText(text);
  Notify("textDocument/didOpen",
         {{"textDocument", {{"uri", uri}, {"languageId", languageId}, {"version", doc.Version}, {"text", text}}}});
}

void LanguageClient::ChangeDocument(const std::string &uri, const std::string &text) {
  CE_PROFILE_FUNCTION();
  auto it = m_Documents.find(uri);
  if (it == m_Documents.end() || it->second.Text == text)
    return;
  Document &doc = it->second;
  doc.SetText(text);
  ++doc.Version;
  Notify("textDocument/didChange", {{"textDocument", {{"uri", uri}, {"version", doc.Version}}},
                                    {"contentChanges", Json::array({{{"text", text}}})}});
}

void LanguageClient::SaveDocument(const std::string &uri) {
  CE_PROFILE_FUNCTION();
  if (m_Documents.contains(uri))
    Notify("textDocument/didSave", {{"textDocument", {{"uri", uri}}}});
}

void LanguageClient::CloseDocument(const std::string &uri) {
  CE_PROFILE_FUNCTION();
  if (!m_Documents.erase(uri))
    return;
  m_Diagnostics.erase(uri);
  ++m_DiagnosticsVersion;
  Notify("textDocument/didClose", {{"textDocument", {{"uri", uri}}}});
}

const std::vector<CodeDiagnostic> &LanguageClient::GetDiagnostics(const std::string &uri) const {
  CE_PROFILE_FUNCTION();
  static const std::vector<CodeDiagnostic> s_None;
  auto it = m_Diagnostics.find(uri);
  return it != m_Diagnostics.end() ? it->second : s_None;
}

// ---- Positions -------------------------------------------------------------------------------

const LanguageClient::Document *LanguageClient::FindDocument(const std::string &uri) const {
  CE_PROFILE_FUNCTION();
  auto it = m_Documents.find(uri);
  return it != m_Documents.end() ? &it->second : nullptr;
}

Json LanguageClient::ToLsp(const std::string &uri, const TextPosition &position) const {
  CE_PROFILE_FUNCTION();
  int character = position.Column;
  if (const Document *doc = FindDocument(uri))
    character = Utf8ToUtf16Column(doc->Line(position.Line), position.Column);
  return {{"line", position.Line}, {"character", character}};
}

TextPosition LanguageClient::FromLsp(const std::string &uri, const Json &position) const {
  CE_PROFILE_FUNCTION();
  TextPosition out;
  out.Line = position.value("line", 0);
  out.Column = position.value("character", 0);
  if (const Document *doc = FindDocument(uri))
    out.Column = Utf16ToUtf8Column(doc->Line(out.Line), out.Column);
  return out;
}

TextRange LanguageClient::RangeFromLsp(const std::string &uri, const Json &range) const {
  CE_PROFILE_FUNCTION();
  if (!range.is_object())
    return {};
  return {FromLsp(uri, range.value("start", Json::object())), FromLsp(uri, range.value("end", Json::object()))};
}

std::vector<CodeLocation> LanguageClient::LocationsFromLsp(const Json &result) const {
  CE_PROFILE_FUNCTION();
  std::vector<CodeLocation> out;
  auto add = [&](const Json &loc) {
    if (!loc.is_object())
      return;
    CodeLocation l;
    l.Uri = loc.value("uri", loc.value("targetUri", ""));
    l.Path = UriToPath(l.Uri);
    const Json range = loc.contains("targetSelectionRange") ? loc["targetSelectionRange"] : loc.value("range", Json::object());
    if (FindDocument(l.Uri)) {
      l.Range = RangeFromLsp(l.Uri, range);
    } else {
      // Not open here: convert against the file on disk.
      Document disk;
      std::ifstream in(l.Path, std::ios::binary);
      std::stringstream ss;
      ss << in.rdbuf();
      disk.SetText(ss.str());
      auto conv = [&](const Json &p) {
        TextPosition t{p.value("line", 0), p.value("character", 0)};
        t.Column = Utf16ToUtf8Column(disk.Line(t.Line), t.Column);
        return t;
      };
      l.Range = {conv(range.value("start", Json::object())), conv(range.value("end", Json::object()))};
    }
    out.push_back(std::move(l));
  };
  if (result.is_array())
    for (const Json &loc : result)
      add(loc);
  else
    add(result);
  return out;
}

} // namespace CatEngine
