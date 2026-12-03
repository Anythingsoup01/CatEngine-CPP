#pragma once

#include "CatScriptCore/InternalCalls/InternalCalls.h"

#include <cstdint>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

namespace CatEngine {

// A value read from (or bound into) a database.
struct DatabaseValue {
  enum class Type : int32_t { Null = 0, Integer = 1, Real = 2, Text = 3, Blob = 4 };
  Type Kind = Type::Null;
  int64_t Integer = 0;
  double Real = 0.0;
  std::string Bytes; // text, or a blob's bytes

  bool IsNull() const { return Kind == Type::Null; }
  int64_t AsInt(int64_t fallback = 0) const {
    return Kind == Type::Integer ? Integer : Kind == Type::Real ? (int64_t)Real : fallback;
  }
  double AsReal(double fallback = 0.0) const {
    return Kind == Type::Real ? Real : Kind == Type::Integer ? (double)Integer : fallback;
  }
  const std::string &AsText() const { return Bytes; }
};

// One row of a query's result: its columns by name (or by position).
struct DatabaseRow {
  std::vector<std::string> Names;
  std::vector<DatabaseValue> Values;

  const DatabaseValue &operator[](size_t column) const {
    static const DatabaseValue none;
    return column < Values.size() ? Values[column] : none;
  }
  const DatabaseValue &operator[](const std::string &name) const {
    static const DatabaseValue none;
    for (size_t i = 0; i < Names.size(); ++i)
      if (Names[i] == name)
        return Values[i];
    return none;
  }
  bool Has(const std::string &name) const {
    for (const auto &n : Names)
      if (n == name)
        return true;
    return false;
  }
};

// A blob parameter (bytes, not text).
struct DatabaseBlob {
  std::vector<uint8_t> Bytes;
};

// An SQLite database (API 19): a game server's accounts, characters, inventories.
//
//   Database db = Database::Open("world.db");           // in the game's data folder
//   db.Execute("CREATE TABLE IF NOT EXISTS players (id INTEGER PRIMARY KEY, name TEXT UNIQUE, gold INTEGER)");
//   db.Execute("INSERT INTO players (name, gold) VALUES (?, ?)", name, 100);
//   for (const DatabaseRow &row : db.Query("SELECT id, gold FROM players WHERE name = ?", name))
//     Console::Log("{} has {}", row["id"].AsInt(), row["gold"].AsInt());
//   { Database::Transaction t(db); ...; t.Commit(); }      // all or nothing
//
// Values go in as ? parameters, never pasted into the SQL. A relative path is in the game's data
// folder (Application::GetDataPath; a dedicated server's DataFolder). Desktop and server builds;
// on Android opening fails (databases are for game servers). Closed when the game stops, or by
// Close. Copies share the same connection.
class Database {
public:
  Database() = default;
  static Database Open(const std::string &path) {
    Database db;
    db.m_Handle = Database_Open ? Database_Open(path.c_str()) : 0;
    return db;
  }
  explicit operator bool() const { return m_Handle != 0; }
  void Close() {
    if (m_Handle && Database_Close)
      Database_Close(m_Handle);
    m_Handle = 0;
  }

  // Runs a statement that returns no rows (or ignores them). False on an error (LastError).
  template <typename... Args> bool Execute(const std::string &sql, Args &&...args) {
    const uint32_t stmt = Prepare(sql, std::forward<Args>(args)...);
    if (!stmt)
      return false;
    int32_t rc;
    while ((rc = Database_Step(stmt)) == 1) {
    }
    Database_Finalize(stmt);
    return rc == 0;
  }
  // Runs a query and returns its rows (empty on an error: LastError says).
  template <typename... Args> std::vector<DatabaseRow> Query(const std::string &sql, Args &&...args) {
    std::vector<DatabaseRow> rows;
    const uint32_t stmt = Prepare(sql, std::forward<Args>(args)...);
    if (!stmt)
      return rows;
    const int32_t columns = Database_ColumnCount(stmt);
    std::vector<std::string> names;
    for (int32_t c = 0; c < columns; ++c)
      names.emplace_back(Database_ColumnName(stmt, c));
    while (Database_Step(stmt) == 1) {
      DatabaseRow row;
      row.Names = names;
      row.Values.resize(columns);
      for (int32_t c = 0; c < columns; ++c) {
        DatabaseValue &v = row.Values[c];
        v.Kind = (DatabaseValue::Type)Database_ColumnType(stmt, c);
        if (v.Kind == DatabaseValue::Type::Integer)
          v.Integer = Database_ColumnInteger(stmt, c);
        else if (v.Kind == DatabaseValue::Type::Real)
          v.Real = Database_ColumnReal(stmt, c);
        else if (v.Kind == DatabaseValue::Type::Text || v.Kind == DatabaseValue::Type::Blob) {
          const uint8_t *data = nullptr;
          const int32_t size = Database_ColumnBytes(stmt, c, &data);
          if (data && size > 0)
            v.Bytes.assign((const char *)data, (size_t)size);
        }
      }
      rows.push_back(std::move(row));
    }
    Database_Finalize(stmt);
    return rows;
  }
  // The first row, if there is one.
  template <typename... Args> bool QueryOne(DatabaseRow &out, const std::string &sql, Args &&...args) {
    std::vector<DatabaseRow> rows = Query(sql, std::forward<Args>(args)...);
    if (rows.empty())
      return false;
    out = std::move(rows.front());
    return true;
  }

  int64_t LastInsertID() const { return m_Handle && Database_GetInfo ? Database_GetInfo(m_Handle, 0) : 0; }
  int64_t Changes() const { return m_Handle && Database_GetInfo ? Database_GetInfo(m_Handle, 1) : 0; }
  // The last error ("" if none). On a database that didn't open: why it didn't.
  std::string LastError() const {
    const char *e = Database_LastError ? Database_LastError(m_Handle) : "this engine has no databases (script API 19)";
    return e ? e : "";
  }

  // All or nothing: rolled back unless committed before it goes out of scope.
  class Transaction {
  public:
    explicit Transaction(Database &db) : m_Db(db) { m_Open = m_Db.Execute("BEGIN IMMEDIATE"); }
    ~Transaction() {
      if (m_Open)
        m_Db.Execute("ROLLBACK");
    }
    Transaction(const Transaction &) = delete;
    Transaction &operator=(const Transaction &) = delete;
    bool IsOpen() const { return m_Open; }
    bool Commit() {
      if (!m_Open)
        return false;
      m_Open = false;
      return m_Db.Execute("COMMIT");
    }

  private:
    Database &m_Db;
    bool m_Open = false;
  };

private:
  uint32_t m_Handle = 0;

  template <typename... Args> uint32_t Prepare(const std::string &sql, Args &&...args) {
    if (!m_Handle || !Database_Prepare)
      return 0;
    const uint32_t stmt = Database_Prepare(m_Handle, sql.c_str());
    if (!stmt)
      return 0;
    int32_t index = 1;
    bool ok = true;
    ((ok = ok && BindOne(stmt, index++, std::forward<Args>(args))), ...);
    if (!ok) {
      Database_Finalize(stmt);
      return 0;
    }
    return stmt;
  }
  static bool BindOne(uint32_t stmt, int32_t i, std::nullptr_t) {
    return Database_Bind(stmt, i, (int32_t)DatabaseValue::Type::Null, 0, 0.0, nullptr, 0);
  }
  static bool BindOne(uint32_t stmt, int32_t i, const std::string &s) {
    return Database_Bind(stmt, i, (int32_t)DatabaseValue::Type::Text, 0, 0.0, (const uint8_t *)s.data(), (int32_t)s.size());
  }
  static bool BindOne(uint32_t stmt, int32_t i, const char *s) { return BindOne(stmt, i, std::string(s ? s : "")); }
  static bool BindOne(uint32_t stmt, int32_t i, const DatabaseBlob &b) {
    return Database_Bind(stmt, i, (int32_t)DatabaseValue::Type::Blob, 0, 0.0, b.Bytes.data(), (int32_t)b.Bytes.size());
  }
  static bool BindOne(uint32_t stmt, int32_t i, const DatabaseValue &v) {
    return Database_Bind(stmt, i, (int32_t)v.Kind, v.Integer, v.Real, (const uint8_t *)v.Bytes.data(), (int32_t)v.Bytes.size());
  }
  template <typename T> static std::enable_if_t<std::is_arithmetic_v<std::decay_t<T>>, bool> BindOne(uint32_t stmt, int32_t i, T value) {
    if constexpr (std::is_floating_point_v<std::decay_t<T>>)
      return Database_Bind(stmt, i, (int32_t)DatabaseValue::Type::Real, 0, (double)value, nullptr, 0);
    else
      return Database_Bind(stmt, i, (int32_t)DatabaseValue::Type::Integer, (int64_t)value, 0.0, nullptr, 0);
  }
};

// Passwords (API 19): a salted PBKDF2-SHA256 hash to store, checked against what someone types.
// Desktop and server builds.
class Crypto {
public:
  static std::string HashPassword(const std::string &password) {
    const char *h = Crypto_HashPassword ? Crypto_HashPassword(password.c_str()) : nullptr;
    return h ? std::string(h) : std::string();
  }
  static bool VerifyPassword(const std::string &password, const std::string &stored) {
    return Crypto_VerifyPassword && Crypto_VerifyPassword(password.c_str(), stored.c_str());
  }
  // Unpredictable bytes (session tokens, salts).
  static std::vector<uint8_t> RandomBytes(size_t count) {
    std::vector<uint8_t> out(count);
    if (!Crypto_RandomBytes || !Crypto_RandomBytes(out.data(), (int32_t)count))
      out.clear();
    return out;
  }
  // RandomBytes as hex (a token to hand a client).
  static std::string RandomToken(size_t bytes = 16) {
    static const char *digits = "0123456789abcdef";
    std::string s;
    for (uint8_t b : RandomBytes(bytes)) {
      s += digits[b >> 4];
      s += digits[b & 15];
    }
    return s;
  }
};

} // namespace CatEngine
