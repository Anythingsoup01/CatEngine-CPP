#pragma once

// ---------------------------------------------------------------------------------------------
// ShaderPack: a game's shaders, compiled ahead of time and carried in its executable.
//
// A build platform (CatBuild-Linux...) compiles every shader the game uses to SPIR-V and appends
// the pack to the game's executable; the engine reads it back from its own executable when it
// starts, and a shader whose GLSL is in it isn't compiled again (one that isn't, a shader made
// while the game runs, still is). The engine's shader files (Resources/Shader/...) are in it as
// text, so a game doesn't ship them.
//
// Standard library only: build platforms include it without the rest of the engine.
//
// Layout, all integers little-endian:
//   pack:     "CSPK" u32 version  u32 count  entry*count
//   entry:    u8 kind  u64 key  u32 nameLength name  u32 dataLength data
//               kind 1 SPIR-V: key = Key(stage, glsl); data = the words; name = what it is (logs)
//               kind 2 file:   key = Key('f', path);  data = the file's text; name = its path
//   trailer:  u64 packLength  "CATSHPK1"   (the last 16 bytes of the executable)
// ---------------------------------------------------------------------------------------------

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace CatEngine::ShaderPack {

constexpr uint32_t kVersion = 1;
constexpr char kTrailerMagic[8] = {'C', 'A', 'T', 'S', 'H', 'P', 'K', '1'};

enum class Kind : uint8_t { Spirv = 1, File = 2 };
enum class Stage : char { Vertex = 'v', Fragment = 'f' };

// What a shader stage is found by: its GLSL (exactly as compiled) and its stage. FNV-1a, 64 bits.
inline uint64_t Key(char tag, std::string_view text) {
  uint64_t hash = 14695981039346656037ull;
  auto mix = [&hash](unsigned char c) {
    hash ^= c;
    hash *= 1099511628211ull;
  };
  mix((unsigned char)tag);
  for (char c : text)
    mix((unsigned char)c);
  return hash;
}
inline uint64_t Key(Stage stage, std::string_view glsl) { return Key((char)stage, glsl); }
// A file by the path the engine opens it with ("Resources/Shader/2D/QuadShader.vert": '/' only).
inline uint64_t FileKey(const std::filesystem::path &path) { return Key('F', path.generic_string()); }

struct Entry {
  Kind Type = Kind::Spirv;
  uint64_t Key = 0;
  std::string Name;
  std::string Data; // SPIR-V words, or a file's text
};

struct Pack {
  std::unordered_map<uint64_t, Entry> Spirv; // by Key(stage, glsl)
  std::unordered_map<uint64_t, Entry> Files; // by FileKey(path)

  void AddSpirv(Stage stage, std::string_view glsl, std::string name, const std::vector<uint32_t> &words) {
    Entry e{Kind::Spirv, Key(stage, glsl), std::move(name), std::string((const char *)words.data(), words.size() * 4)};
    Spirv[e.Key] = std::move(e);
  }
  void AddFile(const std::filesystem::path &path, std::string text) {
    Entry e{Kind::File, FileKey(path), path.generic_string(), std::move(text)};
    Files[e.Key] = std::move(e);
  }
  const Entry *FindSpirv(Stage stage, std::string_view glsl) const {
    auto it = Spirv.find(Key(stage, glsl));
    return it != Spirv.end() ? &it->second : nullptr;
  }
  const Entry *FindFile(const std::filesystem::path &path) const {
    auto it = Files.find(FileKey(path));
    return it != Files.end() ? &it->second : nullptr;
  }
  bool Empty() const { return Spirv.empty() && Files.empty(); }
};

namespace Detail {
inline void Put(std::string &out, const void *data, size_t size) { out.append((const char *)data, size); }
template <typename T> void PutInt(std::string &out, T value) {
  for (size_t i = 0; i < sizeof(T); ++i)
    out.push_back((char)((uint64_t)value >> (8 * i) & 0xFF));
}
template <typename T> bool GetInt(std::string_view &in, T &value) {
  if (in.size() < sizeof(T))
    return false;
  uint64_t v = 0;
  for (size_t i = 0; i < sizeof(T); ++i)
    v |= (uint64_t)(unsigned char)in[i] << (8 * i);
  value = (T)v;
  in.remove_prefix(sizeof(T));
  return true;
}
inline bool GetString(std::string_view &in, std::string &value) {
  uint32_t length = 0;
  if (!GetInt(in, length) || in.size() < length)
    return false;
  value.assign(in.data(), length);
  in.remove_prefix(length);
  return true;
}
} // namespace Detail

inline std::string Serialize(const Pack &pack) {
  using namespace Detail;
  std::string out = "CSPK";
  PutInt<uint32_t>(out, kVersion);
  PutInt<uint32_t>(out, (uint32_t)(pack.Spirv.size() + pack.Files.size()));
  for (const auto *map : {&pack.Spirv, &pack.Files})
    for (const auto &[key, e] : *map) {
      PutInt<uint8_t>(out, (uint8_t)e.Type);
      PutInt<uint64_t>(out, e.Key);
      PutInt<uint32_t>(out, (uint32_t)e.Name.size());
      Put(out, e.Name.data(), e.Name.size());
      PutInt<uint32_t>(out, (uint32_t)e.Data.size());
      Put(out, e.Data.data(), e.Data.size());
    }
  return out;
}

inline bool Deserialize(std::string_view in, Pack &pack) {
  using namespace Detail;
  uint32_t version = 0, count = 0;
  if (in.size() < 4 || in.substr(0, 4) != "CSPK")
    return false;
  in.remove_prefix(4);
  if (!GetInt(in, version) || version != kVersion || !GetInt(in, count))
    return false;
  for (uint32_t i = 0; i < count; ++i) {
    Entry e;
    uint8_t type = 0;
    if (!GetInt(in, type) || !GetInt(in, e.Key) || !GetString(in, e.Name) || !GetString(in, e.Data))
      return false;
    e.Type = (Kind)type;
    if (e.Type == Kind::Spirv)
      pack.Spirv[e.Key] = std::move(e);
    else if (e.Type == Kind::File)
      pack.Files[e.Key] = std::move(e);
  }
  return true;
}

// Appends `pack` to the end of `executable` (after it's stripped: strip drops what follows the
// last section).
inline bool AppendTo(const std::filesystem::path &executable, const Pack &pack) {
  const std::string bytes = Serialize(pack);
  std::ofstream out(executable, std::ios::binary | std::ios::app);
  if (!out)
    return false;
  out.write(bytes.data(), (std::streamsize)bytes.size());
  std::string trailer;
  Detail::PutInt<uint64_t>(trailer, bytes.size());
  trailer.append(kTrailerMagic, sizeof(kTrailerMagic));
  out.write(trailer.data(), (std::streamsize)trailer.size());
  return (bool)out;
}

// Reads the pack at the end of `executable`. False (and `pack` untouched) if it hasn't one.
inline bool ReadFrom(const std::filesystem::path &executable, Pack &pack) {
  std::ifstream in(executable, std::ios::binary | std::ios::ate);
  if (!in)
    return false;
  const std::streamoff size = in.tellg();
  if (size < 16)
    return false;
  char trailer[16];
  in.seekg(size - 16);
  if (!in.read(trailer, 16) || std::memcmp(trailer + 8, kTrailerMagic, 8) != 0)
    return false;
  uint64_t length = 0;
  std::string_view lengthBytes(trailer, 8);
  Detail::GetInt(lengthBytes, length);
  if (length == 0 || (std::streamoff)length > size - 16)
    return false;
  std::string bytes((size_t)length, '\0');
  in.seekg(size - 16 - (std::streamoff)length);
  if (!in.read(bytes.data(), (std::streamsize)length))
    return false;
  Pack read;
  if (!Deserialize(bytes, read))
    return false;
  pack = std::move(read);
  return true;
}

} // namespace CatEngine::ShaderPack
