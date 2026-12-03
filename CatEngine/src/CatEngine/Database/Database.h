#pragma once

#include <cstdint>
#include <string>

namespace CatEngine {

// Databases for scripts: SQLite files (a game server's accounts, characters, inventories).
// Scripts open one by path (relative: in the game's data folder, GetDataPath), prepare
// statements with ? parameters, bind values, step through rows and read columns. Handles are
// numbers (0: none); everything a scene's scripts opened closes when it stops playing.
// Desktop and server builds; on Android (no networking there yet) opening one fails, saying so.
class Database {
public:
  enum class ValueType : int32_t { Null = 0, Integer = 1, Real = 2, Text = 3, Blob = 4 };

  static uint32_t Open(const std::string &path); // 0 if it couldn't (LastError(0) says why)
  static void Close(uint32_t database);
  static void CloseAll();

  static uint32_t Prepare(uint32_t database, const std::string &sql); // 0 on error
  // index from 1, as SQLite counts; data: text (UTF-8) or blob bytes
  static bool Bind(uint32_t statement, int32_t index, ValueType type, int64_t integer, double real,
                   const uint8_t *data, int32_t size);
  static int32_t Step(uint32_t statement); // 1 a row, 0 done, -1 an error
  static bool Reset(uint32_t statement);   // to run it again (bindings kept)
  static void Finalize(uint32_t statement);

  static int32_t ColumnCount(uint32_t statement);
  static const char *ColumnName(uint32_t statement, int32_t column);
  static ValueType ColumnType(uint32_t statement, int32_t column);
  static int64_t ColumnInteger(uint32_t statement, int32_t column);
  static double ColumnReal(uint32_t statement, int32_t column);
  static int32_t ColumnBytes(uint32_t statement, int32_t column, const uint8_t **data); // text or blob

  static int64_t LastInsertID(uint32_t database);
  static int64_t Changes(uint32_t database); // rows the last statement changed
  // The last error on a database (0: the last Open's), or "".
  static const char *LastError(uint32_t database);
};

// Passwords and random bytes, for accounts: PBKDF2-HMAC-SHA256 with a random salt, stored as
// "pbkdf2-sha256$<iterations>$<salt hex>$<hash hex>". Desktop and server builds (OpenSSL).
class Crypto {
public:
  static std::string HashPassword(const std::string &password); // "" if it couldn't
  static bool VerifyPassword(const std::string &password, const std::string &stored);
  static bool RandomBytes(uint8_t *out, size_t count);
};

} // namespace CatEngine
