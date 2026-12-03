#include "cepch.h" // IWYU pragma: keep

#include "Database.h"

#include <random>

// Android: no databases or password hashing yet (game servers run on Linux; an Android game is a
// client, and Android builds have no networking yet). Opening a database fails, saying so.

namespace CatEngine {

namespace {
const char *kWhy = "databases aren't available on this platform (they're for game servers, on Linux)";
}

uint32_t Database::Open(const std::string &path) {
  CE_CLI_ERROR("Database: couldn't open {}: {}", path, kWhy);
  return 0;
}
void Database::Close(uint32_t) {}
void Database::CloseAll() {}
uint32_t Database::Prepare(uint32_t, const std::string &) { return 0; }
bool Database::Bind(uint32_t, int32_t, ValueType, int64_t, double, const uint8_t *, int32_t) { return false; }
int32_t Database::Step(uint32_t) { return -1; }
bool Database::Reset(uint32_t) { return false; }
void Database::Finalize(uint32_t) {}
int32_t Database::ColumnCount(uint32_t) { return 0; }
const char *Database::ColumnName(uint32_t, int32_t) { return ""; }
Database::ValueType Database::ColumnType(uint32_t, int32_t) { return ValueType::Null; }
int64_t Database::ColumnInteger(uint32_t, int32_t) { return 0; }
double Database::ColumnReal(uint32_t, int32_t) { return 0.0; }
int32_t Database::ColumnBytes(uint32_t, int32_t, const uint8_t **data) {
  if (data)
    *data = nullptr;
  return 0;
}
int64_t Database::LastInsertID(uint32_t) { return 0; }
int64_t Database::Changes(uint32_t) { return 0; }
const char *Database::LastError(uint32_t) { return kWhy; }

std::string Crypto::HashPassword(const std::string &) { return {}; }
bool Crypto::VerifyPassword(const std::string &, const std::string &) { return false; }
bool Crypto::RandomBytes(uint8_t *out, size_t count) {
  std::random_device device;
  for (size_t i = 0; i < count; ++i)
    out[i] = (uint8_t)device();
  return true;
}

} // namespace CatEngine
