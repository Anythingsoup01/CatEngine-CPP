#include "cepch.h" // IWYU pragma: keep

#include "Database.h"

#include "CatEngine/Core/DataPath.h"

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <sqlite3.h>

#include <unordered_map>

namespace CatEngine {

namespace {
struct Statement {
  sqlite3_stmt *Handle = nullptr;
  uint32_t Database = 0;
};
std::unordered_map<uint32_t, sqlite3 *> s_Databases;
std::unordered_map<uint32_t, Statement> s_Statements;
uint32_t s_NextDatabase = 1, s_NextStatement = 1;
std::string s_OpenError;

sqlite3 *Db(uint32_t id) {
  auto it = s_Databases.find(id);
  return it == s_Databases.end() ? nullptr : it->second;
}
sqlite3_stmt *Stmt(uint32_t id) {
  auto it = s_Statements.find(id);
  return it == s_Statements.end() ? nullptr : it->second.Handle;
}
} // namespace

uint32_t Database::Open(const std::string &path) {
  std::filesystem::path file(path);
  if (path != ":memory:" && file.is_relative()) {
    const std::filesystem::path data = GetDataPath();
    if (data.empty()) {
      s_OpenError = "the game has no data folder";
      CE_CLI_ERROR("Database: couldn't open {}: {}", path, s_OpenError);
      return 0;
    }
    file = data / file;
  }
  if (file.has_parent_path() && path != ":memory:") {
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
  }
  sqlite3 *db = nullptr;
  const int rc = sqlite3_open_v2(file.string().c_str(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX, nullptr);
  if (rc != SQLITE_OK) {
    s_OpenError = db ? sqlite3_errmsg(db) : sqlite3_errstr(rc);
    if (db)
      sqlite3_close(db);
    CE_CLI_ERROR("Database: couldn't open {}: {}", file.string(), s_OpenError);
    return 0;
  }
  // Waits a little for another process holding it; writes ahead (crash-safe, readers don't block).
  sqlite3_busy_timeout(db, 2000);
  sqlite3_exec(db, "PRAGMA journal_mode=WAL; PRAGMA foreign_keys=ON;", nullptr, nullptr, nullptr);
  s_OpenError.clear();
  const uint32_t id = s_NextDatabase++;
  s_Databases[id] = db;
  CE_CLI_INFO("Database: opened {}", file.string());
  return id;
}

void Database::Close(uint32_t database) {
  sqlite3 *db = Db(database);
  if (!db)
    return;
  for (auto it = s_Statements.begin(); it != s_Statements.end();) {
    if (it->second.Database == database) {
      sqlite3_finalize(it->second.Handle);
      it = s_Statements.erase(it);
    } else {
      ++it;
    }
  }
  sqlite3_close(db);
  s_Databases.erase(database);
}

void Database::CloseAll() {
  while (!s_Databases.empty())
    Close(s_Databases.begin()->first);
}

uint32_t Database::Prepare(uint32_t database, const std::string &sql) {
  sqlite3 *db = Db(database);
  if (!db)
    return 0;
  sqlite3_stmt *stmt = nullptr;
  if (sqlite3_prepare_v2(db, sql.c_str(), (int)sql.size(), &stmt, nullptr) != SQLITE_OK || !stmt) {
    CE_CLI_ERROR("Database: {} (in: {})", sqlite3_errmsg(db), sql);
    if (stmt)
      sqlite3_finalize(stmt);
    return 0;
  }
  const uint32_t id = s_NextStatement++;
  s_Statements[id] = {stmt, database};
  return id;
}

bool Database::Bind(uint32_t statement, int32_t index, ValueType type, int64_t integer, double real,
                    const uint8_t *data, int32_t size) {
  sqlite3_stmt *stmt = Stmt(statement);
  if (!stmt)
    return false;
  int rc = SQLITE_MISUSE;
  switch (type) {
  case ValueType::Null:
    rc = sqlite3_bind_null(stmt, index);
    break;
  case ValueType::Integer:
    rc = sqlite3_bind_int64(stmt, index, integer);
    break;
  case ValueType::Real:
    rc = sqlite3_bind_double(stmt, index, real);
    break;
  case ValueType::Text:
    rc = sqlite3_bind_text(stmt, index, data ? (const char *)data : "", data ? size : 0, SQLITE_TRANSIENT);
    break;
  case ValueType::Blob:
    rc = sqlite3_bind_blob(stmt, index, data, data ? size : 0, SQLITE_TRANSIENT);
    break;
  }
  if (rc != SQLITE_OK)
    CE_CLI_ERROR("Database: couldn't bind parameter {}: {}", index, sqlite3_errstr(rc));
  return rc == SQLITE_OK;
}

int32_t Database::Step(uint32_t statement) {
  sqlite3_stmt *stmt = Stmt(statement);
  if (!stmt)
    return -1;
  const int rc = sqlite3_step(stmt);
  if (rc == SQLITE_ROW)
    return 1;
  if (rc == SQLITE_DONE)
    return 0;
  CE_CLI_ERROR("Database: {} (in: {})", sqlite3_errmsg(sqlite3_db_handle(stmt)), sqlite3_sql(stmt));
  return -1;
}

bool Database::Reset(uint32_t statement) {
  sqlite3_stmt *stmt = Stmt(statement);
  return stmt && sqlite3_reset(stmt) == SQLITE_OK;
}

void Database::Finalize(uint32_t statement) {
  if (sqlite3_stmt *stmt = Stmt(statement)) {
    sqlite3_finalize(stmt);
    s_Statements.erase(statement);
  }
}

int32_t Database::ColumnCount(uint32_t statement) {
  sqlite3_stmt *stmt = Stmt(statement);
  return stmt ? sqlite3_column_count(stmt) : 0;
}
const char *Database::ColumnName(uint32_t statement, int32_t column) {
  sqlite3_stmt *stmt = Stmt(statement);
  const char *name = stmt ? sqlite3_column_name(stmt, column) : nullptr;
  return name ? name : "";
}
Database::ValueType Database::ColumnType(uint32_t statement, int32_t column) {
  sqlite3_stmt *stmt = Stmt(statement);
  if (!stmt)
    return ValueType::Null;
  switch (sqlite3_column_type(stmt, column)) {
  case SQLITE_INTEGER:
    return ValueType::Integer;
  case SQLITE_FLOAT:
    return ValueType::Real;
  case SQLITE_TEXT:
    return ValueType::Text;
  case SQLITE_BLOB:
    return ValueType::Blob;
  default:
    return ValueType::Null;
  }
}
int64_t Database::ColumnInteger(uint32_t statement, int32_t column) {
  sqlite3_stmt *stmt = Stmt(statement);
  return stmt ? sqlite3_column_int64(stmt, column) : 0;
}
double Database::ColumnReal(uint32_t statement, int32_t column) {
  sqlite3_stmt *stmt = Stmt(statement);
  return stmt ? sqlite3_column_double(stmt, column) : 0.0;
}
int32_t Database::ColumnBytes(uint32_t statement, int32_t column, const uint8_t **data) {
  sqlite3_stmt *stmt = Stmt(statement);
  if (!stmt) {
    if (data)
      *data = nullptr;
    return 0;
  }
  const uint8_t *bytes = sqlite3_column_type(stmt, column) == SQLITE_BLOB
                             ? (const uint8_t *)sqlite3_column_blob(stmt, column)
                             : (const uint8_t *)sqlite3_column_text(stmt, column);
  if (data)
    *data = bytes;
  return bytes ? sqlite3_column_bytes(stmt, column) : 0;
}

int64_t Database::LastInsertID(uint32_t database) {
  sqlite3 *db = Db(database);
  return db ? sqlite3_last_insert_rowid(db) : 0;
}
int64_t Database::Changes(uint32_t database) {
  sqlite3 *db = Db(database);
  return db ? sqlite3_changes64(db) : 0;
}
const char *Database::LastError(uint32_t database) {
  if (database == 0)
    return s_OpenError.c_str();
  sqlite3 *db = Db(database);
  if (!db)
    return "no such database";
  return sqlite3_errcode(db) == SQLITE_OK ? "" : sqlite3_errmsg(db);
}

// ---- Crypto ----

namespace {
constexpr int kIterations = 120000;
constexpr size_t kSaltBytes = 16, kHashBytes = 32;

std::string Hex(const uint8_t *data, size_t size) {
  static const char *digits = "0123456789abcdef";
  std::string s(size * 2, '0');
  for (size_t i = 0; i < size; ++i) {
    s[2 * i] = digits[data[i] >> 4];
    s[2 * i + 1] = digits[data[i] & 15];
  }
  return s;
}
bool Unhex(const std::string &s, std::vector<uint8_t> &out) {
  if (s.size() % 2)
    return false;
  out.resize(s.size() / 2);
  for (size_t i = 0; i < out.size(); ++i) {
    auto nibble = [](char c) -> int {
      return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
    };
    const int hi = nibble(s[2 * i]), lo = nibble(s[2 * i + 1]);
    if (hi < 0 || lo < 0)
      return false;
    out[i] = (uint8_t)(hi << 4 | lo);
  }
  return true;
}
bool Derive(const std::string &password, const std::vector<uint8_t> &salt, int iterations, std::vector<uint8_t> &out) {
  out.resize(kHashBytes);
  return PKCS5_PBKDF2_HMAC(password.data(), (int)password.size(), salt.data(), (int)salt.size(), iterations, EVP_sha256(),
                           (int)out.size(), out.data()) == 1;
}
} // namespace

bool Crypto::RandomBytes(uint8_t *out, size_t count) { return RAND_bytes(out, (int)count) == 1; }

std::string Crypto::HashPassword(const std::string &password) {
  std::vector<uint8_t> salt(kSaltBytes), hash;
  if (!RandomBytes(salt.data(), salt.size()) || !Derive(password, salt, kIterations, hash))
    return {};
  return "pbkdf2-sha256$" + std::to_string(kIterations) + "$" + Hex(salt.data(), salt.size()) + "$" + Hex(hash.data(), hash.size());
}

bool Crypto::VerifyPassword(const std::string &password, const std::string &stored) {
  // pbkdf2-sha256$<iterations>$<salt>$<hash>
  std::vector<std::string> parts;
  size_t start = 0;
  for (size_t i = 0; i <= stored.size(); ++i)
    if (i == stored.size() || stored[i] == '$') {
      parts.push_back(stored.substr(start, i - start));
      start = i + 1;
    }
  if (parts.size() != 4 || parts[0] != "pbkdf2-sha256")
    return false;
  int iterations = 0;
  try {
    iterations = std::stoi(parts[1]);
  } catch (...) {
    return false;
  }
  std::vector<uint8_t> salt, expected, hash;
  if (iterations < 1 || !Unhex(parts[2], salt) || !Unhex(parts[3], expected) || !Derive(password, salt, iterations, hash))
    return false;
  return hash.size() == expected.size() && CRYPTO_memcmp(hash.data(), expected.data(), hash.size()) == 0;
}

} // namespace CatEngine
