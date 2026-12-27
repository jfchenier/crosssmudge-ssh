#include "activities/apps/lua/InkApp.h"

#if CROSSSMUDGE_HAS_INKAPP

#include <ArduinoJson.h>
#include <GfxRenderer.h>
#include <HalGPIO.h>
#include <HalStorage.h>
#include <I18n.h>
#include <JpegToBmpConverter.h>
#include <Logging.h>
#include <PngToBmpConverter.h>
#include <Utf8.h>
#include <mbedtls/sha256.h>
#include <qrcode.h>
#include <uzlib.h>

#ifdef SIMULATOR
#include <random>
#else
#include <esp_random.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <new>
#include <utility>
#include <vector>

#include "activities/apps/lua/InkTextLayout.h"
#include "fontIds.h"

extern "C" {
#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"
}

namespace ink::inkapp {

namespace {

constexpr char kPrelude[] =
#include "activities/apps/lua/InkAppPrelude.inc"
    ;

constexpr size_t kMaxReadBytes = 512 * 1024;
constexpr int kMaxJsonDepth = 24;

Host& hostOf(lua_State* L) { return *static_cast<Host*>(lua_touserdata(L, lua_upvalueindex(1))); }

int toInt(lua_State* L, int index) { return static_cast<int>(std::lround(luaL_checknumber(L, index))); }

// --- files -------------------------------------------------------------------

struct FileSource {
  HalFile file;
  char buffer[256];
};

const char* readSource(lua_State*, void* data, size_t* size) {
  auto* source = static_cast<FileSource*>(data);
  const int n = source->file.read(source->buffer, sizeof(source->buffer));
  *size = n > 0 ? static_cast<size_t>(n) : 0;
  return n > 0 ? source->buffer : nullptr;
}

// load(path, env) -> function | nil, error
int l_load(lua_State* L) {
  const char* path = luaL_checkstring(L, 1);
  luaL_checktype(L, 2, LUA_TTABLE);
  int status = LUA_ERRFILE;
  {
    // Scoped: nothing below this block may skip closing the file.
    FileSource source;
    if (Storage.openFileForRead("INKAPP", path, source.file)) {
      const char* name = strrchr(path, '/');
      status = lua_load(L, readSource, &source, name ? name + 1 : path, "t");
      source.file.close();
    }
  }
  if (status == LUA_ERRFILE) {
    lua_pushnil(L);
    lua_pushfstring(L, "cannot open %s", path);
    return 2;
  }
  if (status != LUA_OK) {
    lua_pushnil(L);
    lua_insert(L, -2);
    return 2;
  }
  lua_pushvalue(L, 2);
  lua_setupvalue(L, -2, 1);  // _ENV
  return 1;
}

std::string pendingPath(const char* path) { return std::string(path) + ".new"; }

// Reads up to len bytes (all of them when negative). False when absent.
bool readFile(const char* path, size_t offset, long len, std::string& out) {
  // write() replaces a file by removing it and renaming the new one, so after
  // a power cut in between only the new one is there.
  const std::string pending = pendingPath(path);
  if (!Storage.exists(path)) {
    if (!Storage.exists(pending.c_str())) return false;
    path = pending.c_str();
  }
  HalFile file;
  if (!Storage.openFileForRead("INKAPP", path, file)) return false;
  const size_t size = file.size();
  size_t want = offset < size ? size - offset : 0;
  if (len >= 0) want = std::min(want, static_cast<size_t>(len));
  if (want > kMaxReadBytes) {
    LOG_ERR("INKAPP", "%s is too large to read (%u bytes)", path, static_cast<unsigned>(want));
    file.close();
    return false;
  }
  out.resize(want);
  const bool ok = want == 0 || (file.seek(offset) && file.read(out.data(), want) == static_cast<int>(want));
  file.close();
  return ok;
}

// read(path, [offset], [len]) -> string | nil
int l_read(lua_State* L) {
  const char* path = luaL_checkstring(L, 1);
  const auto offset = static_cast<size_t>(std::max<lua_Integer>(0, luaL_optinteger(L, 2, 0)));
  const auto len = static_cast<long>(luaL_optinteger(L, 3, -1));
  std::string data;
  if (!readFile(path, offset, len, data)) return 0;
  lua_pushlstring(L, data.data(), data.size());
  return 1;
}

bool sameContent(const char* path, const char* data, size_t size) {
  if (!Storage.exists(path)) return false;
  HalFile file;
  if (!Storage.openFileForRead("INKAPP", path, file)) return false;
  bool same = file.size() == size;
  char chunk[256];
  for (size_t at = 0; same && at < size;) {
    const int n = file.read(chunk, std::min(sizeof(chunk), size - at));
    same = n > 0 && memcmp(chunk, data + at, static_cast<size_t>(n)) == 0;
    at += same ? static_cast<size_t>(n) : 0;
  }
  file.close();
  return same;
}

bool writeFile(const char* path, const char* data, size_t size) {
  HalFile file;
  if (!Storage.openFileForWrite("INKAPP", path, file)) return false;
  const bool ok = size == 0 || file.write(data, size) == size;
  file.close();
  return ok;
}

// write(path, data) -> bool. Apps save on every refresh, so unchanged data
// isn't written again.
int l_write(lua_State* L) {
  const char* path = luaL_checkstring(L, 1);
  size_t size = 0;
  const char* data = luaL_checklstring(L, 2, &size);
  bool ok = sameContent(path, data, size);
  if (!ok) {
    const std::string dir(path, static_cast<size_t>(strrchr(path, '/') - path));
    const std::string pending = pendingPath(path);
    ok = Storage.ensureDirectoryExists(dir.c_str()) && writeFile(pending.c_str(), data, size);
    if (ok) {
      if (Storage.exists(path)) Storage.remove(path);
      ok = Storage.rename(pending.c_str(), path);
    }
    if (!ok) LOG_ERR("INKAPP", "Could not write %s", path);
  }
  lua_pushboolean(L, ok);
  return 1;
}

int l_exists(lua_State* L) {
  lua_pushboolean(L, Storage.exists(luaL_checkstring(L, 1)));
  return 1;
}

int l_remove(lua_State* L) {
  const char* path = luaL_checkstring(L, 1);
  const std::string pending = pendingPath(path);
  if (Storage.exists(pending.c_str())) Storage.remove(pending.c_str());
  lua_pushboolean(L, !Storage.exists(path) || Storage.remove(path));
  return 1;
}

// size(path) -> bytes | nil
int l_size(lua_State* L) {
  const char* path = luaL_checkstring(L, 1);
  HalFile file;
  const std::string pending = pendingPath(path);
  if (!Storage.exists(path)) path = pending.c_str();
  if (!Storage.exists(path) || !Storage.openFileForRead("INKAPP", path, file)) return 0;
  const bool isFile = !file.isDirectory();
  const size_t size = file.size();
  file.close();
  if (!isFile) return 0;
  lua_pushinteger(L, static_cast<lua_Integer>(size));
  return 1;
}

// append(path, data) -> bool
int l_append(lua_State* L) {
  const char* path = luaL_checkstring(L, 1);
  size_t size = 0;
  const char* data = luaL_checklstring(L, 2, &size);
  const std::string pending = pendingPath(path);
  // Finish a write that a power cut interrupted, or its data would be lost.
  if (!Storage.exists(path) && Storage.exists(pending.c_str())) Storage.rename(pending.c_str(), path);
  const std::string dir(path, static_cast<size_t>(strrchr(path, '/') - path));
  bool ok = Storage.ensureDirectoryExists(dir.c_str());
  if (ok) {
    HalFile file = Storage.open(path, O_RDWR | O_CREAT);
    ok = file.isOpen() && file.seek(file.size()) && (size == 0 || file.write(data, size) == size);
    file.close();
  }
  if (!ok) LOG_ERR("INKAPP", "Could not append to %s", path);
  lua_pushboolean(L, ok);
  return 1;
}

// list(dir) -> { {name, size}, ... }
int l_list(lua_State* L) {
  constexpr int kMaxFiles = 512;
  const char* path = luaL_checkstring(L, 1);
  lua_newtable(L);
  if (!Storage.exists(path)) return 1;
  // Nothing in this block may raise a Lua error: that would skip the closes.
  std::vector<std::pair<std::string, size_t>> found;
  {
    HalFile dir = Storage.open(path);
    if (!dir.isOpen() || !dir.isDirectory()) return 1;
    char name[256];
    for (HalFile entry = dir.openNextFile(); entry && found.size() < kMaxFiles; entry = dir.openNextFile()) {
      if (!entry.isDirectory()) {
        entry.getName(name, sizeof(name));
        const size_t length = strlen(name);
        const bool pending = length > 4 && strcmp(name + length - 4, ".new") == 0;
        if (name[0] != '.' && !pending) found.emplace_back(name, entry.size());
      }
      entry.close();
    }
    dir.close();
  }
  lua_Integer i = 0;
  for (const auto& [name, size] : found) {
    lua_createtable(L, 0, 2);
    lua_pushlstring(L, name.data(), name.size());
    lua_setfield(L, -2, "name");
    lua_pushinteger(L, static_cast<lua_Integer>(size));
    lua_setfield(L, -2, "size");
    lua_rawseti(L, -2, ++i);
  }
  return 1;
}

// --- bytes -------------------------------------------------------------------

// sha256(bytes) -> 32 raw bytes
int l_sha256(lua_State* L) {
  size_t size = 0;
  const auto* data = reinterpret_cast<const unsigned char*>(luaL_checklstring(L, 1, &size));
  unsigned char digest[32];
  if (mbedtls_sha256(data, size, digest, 0) != 0) {
    LOG_ERR("INKAPP", "SHA-256 failed");
    return 0;
  }
  lua_pushlstring(L, reinterpret_cast<const char*>(digest), sizeof(digest));
  return 1;
}

// crc32(bytes) -> signed 32-bit integer
int l_crc32(lua_State* L) {
  size_t size = 0;
  const char* data = luaL_checklstring(L, 1, &size);
  const uint32_t crc = uzlib_crc32(data, static_cast<unsigned>(size), 0);
  lua_pushinteger(L, static_cast<lua_Integer>(static_cast<int32_t>(crc)));
  return 1;
}

// random(count) -> bytes
int l_random(lua_State* L) {
  const auto count = static_cast<size_t>(std::clamp<lua_Integer>(luaL_checkinteger(L, 1), 1, 1024));
  auto* bytes = static_cast<uint8_t*>(lua_newuserdatauv(L, count, 0));
#ifdef SIMULATOR
  std::random_device device;
  for (size_t i = 0; i < count; i++) bytes[i] = static_cast<uint8_t>(device());
#else
  esp_fill_random(bytes, count);
#endif
  lua_pushlstring(L, reinterpret_cast<const char*>(bytes), count);
  return 1;
}

// base64_encode(bytes, urlSafe) -> text. The URL alphabet goes without padding.
int l_base64Encode(lua_State* L) {
  size_t size = 0;
  const auto* in = reinterpret_cast<const uint8_t*>(luaL_checklstring(L, 1, &size));
  const bool url = lua_toboolean(L, 2);
  const char* alphabet = url ? "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_"
                             : "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  luaL_Buffer out;
  luaL_buffinit(L, &out);
  for (size_t i = 0; i < size; i += 3) {
    const size_t left = std::min<size_t>(3, size - i);
    const uint32_t group = in[i] << 16 | (left > 1 ? in[i + 1] << 8 : 0) | (left > 2 ? in[i + 2] : 0);
    for (size_t k = 0; k < 4; k++) {
      if (k <= left) {
        luaL_addchar(&out, alphabet[group >> (18 - 6 * k) & 63]);
      } else if (!url) {
        luaL_addchar(&out, '=');
      }
    }
  }
  luaL_pushresult(&out);
  return 1;
}

int base64Value(char c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (c >= '0' && c <= '9') return c - '0' + 52;
  if (c == '+' || c == '-') return 62;
  if (c == '/' || c == '_') return 63;
  return -1;
}

// base64_decode(text) -> bytes | nil. Takes both alphabets.
int l_base64Decode(lua_State* L) {
  size_t size = 0;
  const char* in = luaL_checklstring(L, 1, &size);
  luaL_Buffer out;
  luaL_buffinit(L, &out);
  uint32_t group = 0;
  int bits = 0;
  for (size_t i = 0; i < size && in[i] != '='; i++) {
    if (in[i] == '\n' || in[i] == '\r' || in[i] == ' ') continue;
    const int value = base64Value(in[i]);
    if (value < 0) {
      lua_pushnil(L);
      return 1;
    }
    group = group << 6 | static_cast<uint32_t>(value);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      luaL_addchar(&out, static_cast<char>(group >> bits & 0xFF));
    }
  }
  luaL_pushresult(&out);
  return 1;
}

// --- JSON --------------------------------------------------------------------

void pushJson(lua_State* L, JsonVariantConst v) {
  // The parser's nesting limit bounds the recursion.
  luaL_checkstack(L, 4, "JSON is nested too deeply");
  if (v.is<JsonObjectConst>()) {
    lua_newtable(L);
    for (JsonPairConst pair : v.as<JsonObjectConst>()) {
      lua_pushlstring(L, pair.key().c_str(), pair.key().size());
      pushJson(L, pair.value());
      lua_rawset(L, -3);
    }
  } else if (v.is<JsonArrayConst>()) {
    lua_newtable(L);
    lua_Integer i = 0;
    for (JsonVariantConst item : v.as<JsonArrayConst>()) {
      pushJson(L, item);
      lua_rawseti(L, -2, ++i);
    }
  } else if (v.is<bool>()) {
    lua_pushboolean(L, v.as<bool>());
  } else if (v.is<lua_Integer>()) {
    lua_pushinteger(L, v.as<lua_Integer>());
  } else if (v.is<double>()) {
    lua_pushnumber(L, static_cast<lua_Number>(v.as<double>()));
  } else if (v.is<const char*>()) {
    const JsonString s = v.as<JsonString>();
    lua_pushlstring(L, s.c_str(), s.size());
  } else {
    lua_pushnil(L);
  }
}

// json_decode(text) -> value | nil, error
int l_jsonDecode(lua_State* L) {
  size_t size = 0;
  const char* text = luaL_checklstring(L, 1, &size);
  JsonDocument doc;
  const auto err = deserializeJson(doc, text, size, DeserializationOption::NestingLimit(kMaxJsonDepth));
  if (err) {
    lua_pushnil(L);
    lua_pushstring(L, err.c_str());
    return 2;
  }
  pushJson(L, doc.as<JsonVariantConst>());
  return 1;
}

void appendJsonString(std::string& out, const char* s, size_t size) {
  out += '"';
  for (size_t i = 0; i < size; i++) {
    const auto c = static_cast<unsigned char>(s[i]);
    if (c == '"' || c == '\\') {
      out += '\\';
      out += static_cast<char>(c);
    } else if (c == '\n') {
      out += "\\n";
    } else if (c < 0x20) {
      char escaped[8];
      snprintf(escaped, sizeof(escaped), "\\u%04x", c);
      out += escaped;
    } else {
      out += static_cast<char>(c);
    }
  }
  out += '"';
}

// Appends the value at the top of the stack. Returns an error, or nullptr.
const char* appendJson(lua_State* L, std::string& out, int depth) {
  if (depth > kMaxJsonDepth || !lua_checkstack(L, 4)) return "nested too deeply";
  char number[32];
  switch (lua_type(L, -1)) {
    case LUA_TNIL:
      out += "null";
      return nullptr;
    case LUA_TBOOLEAN:
      out += lua_toboolean(L, -1) ? "true" : "false";
      return nullptr;
    case LUA_TNUMBER:
      if (lua_isinteger(L, -1)) {
        snprintf(number, sizeof(number), "%lld", static_cast<long long>(lua_tointeger(L, -1)));
      } else {
        const double value = lua_tonumber(L, -1);
        if (!std::isfinite(value)) return "number is not finite";
        snprintf(number, sizeof(number), "%.9g", value);
      }
      out += number;
      return nullptr;
    case LUA_TSTRING: {
      size_t size = 0;
      const char* s = lua_tolstring(L, -1, &size);
      appendJsonString(out, s, size);
      return nullptr;
    }
    case LUA_TTABLE:
      break;
    default:
      return "unsupported type";
  }

  const auto length = static_cast<lua_Integer>(lua_rawlen(L, -1));
  bool isArray = length > 0;
  if (length == 0) {
    lua_pushnil(L);
    isArray = lua_next(L, -2) == 0;  // an empty table is []
    if (!isArray) lua_pop(L, 2);
  }
  if (isArray) {
    out += '[';
    for (lua_Integer i = 1; i <= length; i++) {
      if (i > 1) out += ',';
      lua_rawgeti(L, -1, i);
      const char* err = appendJson(L, out, depth + 1);
      lua_pop(L, 1);
      if (err) return err;
    }
    out += ']';
    return nullptr;
  }
  out += '{';
  bool first = true;
  lua_pushnil(L);
  while (lua_next(L, -2) != 0) {
    // lua_tolstring would turn a number key into a string and break lua_next.
    if (lua_type(L, -2) != LUA_TSTRING) {
      lua_pop(L, 2);
      return "object keys must be strings";
    }
    if (!first) out += ',';
    first = false;
    size_t size = 0;
    const char* key = lua_tolstring(L, -2, &size);
    appendJsonString(out, key, size);
    out += ':';
    const char* err = appendJson(L, out, depth + 1);
    lua_pop(L, 1);
    if (err) {
      lua_pop(L, 1);
      return err;
    }
  }
  out += '}';
  return nullptr;
}

// json_encode(value) -> string | nil, error
int l_jsonEncode(lua_State* L) {
  lua_settop(L, 1);
  std::string out;
  if (const char* err = appendJson(L, out, 0)) {
    lua_pushnil(L);
    lua_pushstring(L, err);
    return 2;
  }
  lua_pushlstring(L, out.data(), out.size());
  return 1;
}

// --- text --------------------------------------------------------------------

struct Face {
  int fontId;
  int scale256;  // 256 draws the font at its own size
};

// Licorice sizes fonts by em height in pixels. Ours are named in points at
// 150 dpi, so 24 px is about 12 pt. A size close to a built-in font uses it as
// is; others scale the nearest one.
Face faceFor(int px) {
  struct Builtin {
    int px;
    int fontId;
  };
  const Builtin fonts[] = {{17, SMALL_FONT_ID},
                           {21, UI_10_FONT_ID},
                           {25, UI_12_FONT_ID},
                           {29, LEXENDDECA_14_FONT_ID},
                           {33, LEXENDDECA_16_FONT_ID}};
  const Builtin* best = &fonts[0];
  for (const auto& font : fonts) {
    if (std::abs(font.px - px) < std::abs(best->px - px)) best = &font;
  }
  const bool close = std::abs(best->px - px) * 10 <= px;
  return {best->fontId, close ? 256 : px * 256 / best->px};
}

EpdFontFamily::Style styleFor(bool bold) { return bold ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR; }

int measure(const GfxRenderer& renderer, const Face& face, const char* text, EpdFontFamily::Style style) {
  if (face.scale256 == 256) return renderer.getTextWidth(face.fontId, text, style);
  int width = 0;
  const auto* p = reinterpret_cast<const unsigned char*>(text);
  while (const uint32_t cp = utf8NextCodepoint(&p)) {
    int32_t advance = 0;
    int top = 0;
    // Rounded per character, as drawScaledCodepoint does.
    if (renderer.getCodepointMetrics(face.fontId, cp, style, advance, top)) {
      width += fp4::toPixel(advance * face.scale256 / 256);
    }
  }
  return width;
}

// Distance from the top of a line_height box to the baseline, with the font
// centred in the box.
int baselineIn(const GfxRenderer& renderer, const Face& face, int lineHeight) {
  const int ascent = renderer.getFontAscenderSize(face.fontId) * face.scale256 / 256;
  const int height = renderer.getLineHeight(face.fontId) * face.scale256 / 256;
  return (lineHeight - height) / 2 + ascent;
}

// measure(text, px, bold) -> width
int l_measure(lua_State* L) {
  const char* text = luaL_checkstring(L, 1);
  lua_pushinteger(L, measure(hostOf(L).renderer, faceFor(toInt(L, 2)), text, styleFor(lua_toboolean(L, 3))));
  return 1;
}

struct AdvanceContext {
  const GfxRenderer& renderer;
  Face face;
  EpdFontFamily::Style style;
};

int32_t advanceOf(const void* context, uint32_t cp) {
  const auto& c = *static_cast<const AdvanceContext*>(context);
  int32_t advance = 0;
  int top = 0;
  if (!c.renderer.getCodepointMetrics(c.face.fontId, cp, c.style, advance, top)) return 0;
  return c.face.scale256 == 256 ? advance : fp4::fromPixel(fp4::toPixel(advance * c.face.scale256 / 256));
}

template <typename E>
E pick(lua_State* L, int index, std::initializer_list<std::pair<const char*, E>> names, E fallback) {
  const char* name = lua_type(L, index) == LUA_TSTRING ? lua_tostring(L, index) : "";
  for (const auto& [candidate, value] : names) {
    if (strcmp(name, candidate) == 0) return value;
  }
  return fallback;
}

// layout(text, px, lineHeight, width, height, gap, wrap, overflow, bold, wantLines)
//   -> count, height, consumed bytes, { line, ... } | nil
int l_layout(lua_State* L) {
  size_t size = 0;
  const char* text = luaL_checklstring(L, 1, &size);
  const AdvanceContext context{hostOf(L).renderer, faceFor(toInt(L, 2)), styleFor(lua_toboolean(L, 9))};
  LayoutOptions options;
  options.lineHeight = toInt(L, 3);
  options.width = toInt(L, 4);
  options.height = toInt(L, 5);
  options.lineGap = toInt(L, 6);
  options.wrap = pick<Wrap>(L, 7, {{"char", Wrap::Char}, {"none", Wrap::None}}, Wrap::Word);
  options.overflow =
      pick<Overflow>(L, 8, {{"ellipsis", Overflow::Ellipsis}, {"visible", Overflow::Visible}}, Overflow::Clip);
  const bool wantLines = lua_toboolean(L, 10);
  const LayoutResult result = layoutText({text, size}, options, {advanceOf, &context});
  lua_pushinteger(L, static_cast<lua_Integer>(result.lines.size()));
  lua_pushinteger(L, result.height);
  lua_pushinteger(L, static_cast<lua_Integer>(result.consumed));
  if (!wantLines) return 3;
  lua_createtable(L, static_cast<int>(result.lines.size()), 0);
  lua_Integer i = 0;
  for (const LayoutLine& line : result.lines) {
    lua_pushlstring(L, text + line.start, line.end - line.start);
    if (line.ellipsis) {
      lua_pushstring(L, "\u2026");
      lua_concat(L, 2);
    }
    lua_rawseti(L, -2, ++i);
  }
  return 4;
}

// covers(text, px) -> bool: whether the font has a glyph for every character
int l_covers(lua_State* L) {
  const auto* p = reinterpret_cast<const unsigned char*>(luaL_checkstring(L, 1));
  const auto& fonts = hostOf(L).renderer.getFontMap();
  const auto font = fonts.find(faceFor(toInt(L, 2)).fontId);
  bool covered = font != fonts.end();
  while (covered) {
    const uint32_t cp = utf8NextCodepoint(&p);
    if (cp == 0) break;
    covered = cp <= ' ' || font->second.hasCodepoint(cp);
  }
  lua_pushboolean(L, covered);
  return 1;
}

// insets() -> top, right, bottom, left: the edges the case covers
int l_insets(lua_State* L) {
  int top = 0, right = 0, bottom = 0, left = 0;
  hostOf(L).renderer.getOrientedViewableTRBL(&top, &right, &bottom, &left);
  for (const int side : {top, right, bottom, left}) lua_pushinteger(L, side);
  return 4;
}

// ascent(px, lineHeight) -> pixels
int l_ascent(lua_State* L) {
  lua_pushinteger(L, baselineIn(hostOf(L).renderer, faceFor(toInt(L, 1)), toInt(L, 2)));
  return 1;
}

// text(x, y, text, px, lineHeight, bold, black)
int l_text(lua_State* L) {
  const GfxRenderer& renderer = hostOf(L).renderer;
  int x = toInt(L, 1);
  const char* text = luaL_checkstring(L, 3);
  const Face face = faceFor(toInt(L, 4));
  const int baseline = toInt(L, 2) + baselineIn(renderer, face, toInt(L, 5));
  const auto style = styleFor(lua_toboolean(L, 6));
  const bool black = lua_toboolean(L, 7);
  if (face.scale256 == 256) {
    renderer.drawText(face.fontId, x, baseline - renderer.getFontAscenderSize(face.fontId), text, black, style);
    return 0;
  }
  const auto* p = reinterpret_cast<const unsigned char*>(text);
  while (const uint32_t cp = utf8NextCodepoint(&p)) {
    x += renderer.drawScaledCodepoint(face.fontId, cp, style, x, baseline, face.scale256, black);
  }
  return 0;
}

// --- shapes ------------------------------------------------------------------

// line(x1, y1, x2, y2, width, black), with round ends
int l_line(lua_State* L) {
  const GfxRenderer& renderer = hostOf(L).renderer;
  const int x1 = toInt(L, 1), y1 = toInt(L, 2), x2 = toInt(L, 3), y2 = toInt(L, 4);
  const int width = std::clamp(toInt(L, 5), 1, 64);
  const bool black = lua_toboolean(L, 6);
  if (width == 1) {
    renderer.drawLine(x1, y1, x2, y2, black);
    return 0;
  }
  const int left = std::min(x1, x2), top = std::min(y1, y2);
  const int w = std::abs(x2 - x1), h = std::abs(y2 - y1);
  if (w == 0 || h == 0) {
    renderer.fillRect(left - (w == 0 ? width / 2 : 0), top - (h == 0 ? width / 2 : 0), w == 0 ? width : w + 1,
                      h == 0 ? width : h + 1, black);
    return 0;
  }
  const float limit = width * width / 4.0f;
  const float dx = static_cast<float>(x2 - x1), dy = static_cast<float>(y2 - y1);
  const float lengthSquared = dx * dx + dy * dy;
  const int lastX = std::min(left + w + width / 2, renderer.getScreenWidth() - 1);
  const int lastY = std::min(top + h + width / 2, renderer.getScreenHeight() - 1);
  for (int y = std::max(0, top - width / 2); y <= lastY; y++) {
    for (int x = std::max(0, left - width / 2); x <= lastX; x++) {
      const float along = std::clamp(((x - x1) * dx + (y - y1) * dy) / lengthSquared, 0.0f, 1.0f);
      const float offX = x - x1 - along * dx, offY = y - y1 - along * dy;
      if (offX * offX + offY * offY < limit) renderer.drawPixel(x, y, black);
    }
  }
  return 0;
}

// polygon({x1, y1, x2, y2, ...}, black), filled
int l_polygon(lua_State* L) {
  luaL_checktype(L, 1, LUA_TTABLE);
  constexpr int kMaxPoints = 128;
  const int count = static_cast<int>(lua_rawlen(L, 1)) / 2;
  if (count < 3 || count > kMaxPoints) return 0;
  // On the Lua heap rather than the 1 KB of stack it would need.
  auto* points = static_cast<int*>(lua_newuserdatauv(L, sizeof(int) * 2 * count, 0));
  for (int i = 0; i < count; i++) {
    for (int axis = 0; axis < 2; axis++) {
      lua_rawgeti(L, 1, i * 2 + axis + 1);
      points[axis * count + i] = toInt(L, -1);
      lua_pop(L, 1);
    }
  }
  hostOf(L).renderer.fillPolygon(points, points + count, count, lua_toboolean(L, 2));
  return 0;
}

// --- images ------------------------------------------------------------------

class StringPrint final : public Print {
 public:
  using Print::write;
  size_t write(uint8_t b) override {
    data += static_cast<char>(b);
    return 1;
  }
  size_t write(const uint8_t* buffer, size_t size) override {
    data.append(reinterpret_cast<const char*>(buffer), size);
    return size;
  }
  std::string data;
};

uint32_t le32(const std::string& s, size_t at) {
  const auto* p = reinterpret_cast<const uint8_t*>(s.data()) + at;
  return p[0] | p[1] << 8 | p[2] << 16 | static_cast<uint32_t>(p[3]) << 24;
}

// Rewrites a 1-bit BMP as top-down rows of whole bytes, 1 = black.
bool unpackBmp(const std::string& bmp, int& width, int& height, std::string& bits) {
  if (bmp.size() < 62 || bmp[0] != 'B' || bmp[1] != 'M' || bmp[28] != 1) return false;
  const uint32_t dataAt = le32(bmp, 10);
  width = static_cast<int32_t>(le32(bmp, 18));
  const auto signedHeight = static_cast<int32_t>(le32(bmp, 22));
  height = std::abs(signedHeight);
  if (width <= 0 || width > 2048 || height == 0 || height > 2048) return false;
  const size_t sourceRow = (static_cast<size_t>(width) + 31) / 32 * 4;
  const size_t row = (static_cast<size_t>(width) + 7) / 8;
  if (dataAt > bmp.size() || bmp.size() - dataAt < sourceRow * height) return false;
  const uint8_t flip = static_cast<uint8_t>(bmp[54]) < 128 ? 0xFF : 0;  // colour 0 is black
  bits.resize(row * height);
  for (int y = 0; y < height; y++) {
    const int sourceY = signedHeight > 0 ? height - 1 - y : y;
    const char* source = bmp.data() + dataAt + sourceRow * sourceY;
    for (size_t i = 0; i < row; i++) bits[row * y + i] = static_cast<char>(source[i] ^ flip);
  }
  return true;
}

uint32_t be(const uint8_t* p, int bytes) {
  uint32_t value = 0;
  for (int i = 0; i < bytes; i++) value = value << 8 | p[i];
  return value;
}

// Reads an image's own size from its header.
bool imageSize(const char* bytes, size_t size, bool isPng, int& width, int& height) {
  const auto* p = reinterpret_cast<const uint8_t*>(bytes);
  if (isPng) {
    if (size < 24) return false;
    width = static_cast<int>(be(p + 16, 4));
    height = static_cast<int>(be(p + 20, 4));
    return width > 0 && height > 0;
  }
  for (size_t at = 2; at + 9 < size && p[at] == 0xFF;) {
    const uint8_t marker = p[at + 1];
    if (marker == 0xFF) {  // fill byte
      at++;
      continue;
    }
    const bool isFrame = marker >= 0xC0 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC;
    if (isFrame) {
      height = static_cast<int>(be(p + at + 5, 2));
      width = static_cast<int>(be(p + at + 7, 2));
      return width > 0 && height > 0;
    }
    at += 2 + be(p + at + 2, 2);
  }
  return false;
}

// decode_image(bytes, maxWidth, maxHeight) -> width, height, bits | nil
int l_decodeImage(lua_State* L) {
  const Host& host = hostOf(L);
  size_t size = 0;
  const char* bytes = luaL_checklstring(L, 1, &size);
  int maxWidth = std::clamp(toInt(L, 2), 1, 1024);
  int maxHeight = std::clamp(toInt(L, 3), 1, 1024);
  const bool isJpeg = size > 3 && memcmp(bytes, "\xFF\xD8\xFF", 3) == 0;
  const bool isPng = size > 4 && memcmp(bytes, "\x89PNG", 4) == 0;
  if (!isJpeg && !isPng) return 0;
  // The converters fill the box they are given; a small image stays small.
  int ownWidth = 0, ownHeight = 0;
  if (imageSize(bytes, size, isPng, ownWidth, ownHeight) && ownWidth <= maxWidth && ownHeight <= maxHeight) {
    maxWidth = ownWidth;
    maxHeight = ownHeight;
  }

  // The converters only read from a file.
  const std::string path = host.storageDir + "/image.tmp";
  if (!Storage.ensureDirectoryExists(host.storageDir.c_str()) || !writeFile(path.c_str(), bytes, size)) return 0;
  StringPrint bmp;
  bool ok = false;
  HalFile file;
  if (Storage.openFileForRead("INKAPP", path, file)) {
    ok = isJpeg ? JpegToBmpConverter::jpegFileTo1BitBmpStreamWithSize(file, bmp, maxWidth, maxHeight)
                : PngToBmpConverter::pngFileTo1BitBmpStreamWithSize(file, bmp, maxWidth, maxHeight);
    file.close();
  }
  Storage.remove(path.c_str());

  int width = 0, height = 0;
  std::string bits;
  if (!ok || !unpackBmp(bmp.data, width, height, bits)) {
    LOG_ERR("INKAPP", "Could not decode a %u byte image", static_cast<unsigned>(size));
    return 0;
  }
  lua_pushinteger(L, width);
  lua_pushinteger(L, height);
  lua_pushlstring(L, bits.data(), bits.size());
  return 3;
}

// qr(text, maxSide) -> side, bits | nil. Every module gets the same whole number
// of pixels, at least one.
int l_qr(lua_State* L) {
  // Bytes each version holds at error correction level M.
  static constexpr uint16_t kCapacity[] = {14,  26,  42,  62,  84,  106, 122, 152, 180, 213,
                                           251, 287, 331, 362, 412, 450, 504, 560, 624, 666};
  size_t size = 0;
  const char* text = luaL_checklstring(L, 1, &size);
  const int maxSide = std::clamp(toInt(L, 2), 0, 1024);
  const auto* fit = std::find_if(std::begin(kCapacity), std::end(kCapacity), [size](uint16_t c) { return size <= c; });
  if (fit == std::end(kCapacity)) return 0;
  const auto version = static_cast<uint8_t>(fit - std::begin(kCapacity) + 1);
  auto* modules = static_cast<uint8_t*>(lua_newuserdatauv(L, qrcode_getBufferSize(version), 0));
  QRCode code;
  if (qrcode_initText(&code, modules, version, ECC_MEDIUM, text) != 0) {
    LOG_ERR("INKAPP", "Could not make a QR code of %u bytes", static_cast<unsigned>(size));
    return 0;
  }
  const int scale = std::max(1, maxSide / code.size);
  const int side = code.size * scale;
  const size_t row = (side + 7) / 8;
  auto* bits = static_cast<char*>(lua_newuserdatauv(L, row * side, 0));
  memset(bits, 0, row * side);
  for (int y = 0; y < side; y++) {
    for (int x = 0; x < side; x++) {
      if (qrcode_getModule(&code, x / scale, y / scale)) bits[row * y + x / 8] |= static_cast<char>(0x80 >> x % 8);
    }
  }
  lua_pushinteger(L, side);
  lua_pushlstring(L, bits, row * side);
  return 2;
}

// blit(x, y, width, height, bits, bitsWidth, bitsHeight, srcX, srcY, srcWidth, srcHeight, invert, turned)
// Scales the source region to width x height. turned draws it upside down.
int l_blit(lua_State* L) {
  const GfxRenderer& renderer = hostOf(L).renderer;
  const int x = toInt(L, 1), y = toInt(L, 2), width = toInt(L, 3), height = toInt(L, 4);
  size_t size = 0;
  const char* bits = luaL_checklstring(L, 5, &size);
  const int bitsWidth = toInt(L, 6), bitsHeight = toInt(L, 7);
  const int srcX = toInt(L, 8), srcY = toInt(L, 9), srcWidth = toInt(L, 10), srcHeight = toInt(L, 11);
  const bool invert = lua_toboolean(L, 12), turned = lua_toboolean(L, 13);
  const int row = (bitsWidth + 7) / 8;
  if (width <= 0 || height <= 0 || width > 4096 || height > 4096 || bitsWidth <= 0 || bitsHeight <= 0 ||
      size < static_cast<size_t>(row) * bitsHeight) {
    return 0;
  }
  if (srcX < 0 || srcY < 0 || srcWidth <= 0 || srcHeight <= 0 || srcX > bitsWidth - srcWidth ||
      srcY > bitsHeight - srcHeight) {
    return 0;
  }
  const int endX = std::min(width, renderer.getScreenWidth() - x);
  const int endY = std::min(height, renderer.getScreenHeight() - y);
  for (int j = std::max(0, -y); j < endY; j++) {
    const int fromJ = turned ? height - 1 - j : j;
    const int top = srcY + fromJ * srcHeight / height;
    const int bottom = std::max(top + 1, srcY + (fromJ + 1) * srcHeight / height);
    for (int i = std::max(0, -x); i < endX; i++) {
      const int fromI = turned ? width - 1 - i : i;
      const int left = srcX + fromI * srcWidth / width;
      const int right = std::max(left + 1, srcX + (fromI + 1) * srcWidth / width);
      // Shrinking: a pixel is black when at least half of what it covers is.
      int black = 0;
      for (int v = top; v < bottom; v++) {
        for (int u = left; u < right; u++) black += bits[row * v + u / 8] >> (7 - u % 8) & 1;
      }
      renderer.drawPixel(x + i, y + j, (black * 2 >= (bottom - top) * (right - left)) != invert);
    }
  }
  return 0;
}

// charging() -> bool
int l_charging(lua_State* L) {
  lua_pushboolean(L, gpio.isUsbConnected());
  return 1;
}

// ask_text(title, text, secret, maxBytes): the activity opens the keyboard
int l_askText(lua_State* L) {
  const char* title = luaL_checkstring(L, 1);
  const char* text = luaL_checkstring(L, 2);
  const auto maxBytes = static_cast<size_t>(std::clamp<lua_Integer>(luaL_checkinteger(L, 4), 1, 1024));
  hostOf(L).textRequest.reset(new (std::nothrow) TextRequest{title, text, lua_toboolean(L, 3) != 0, maxBytes});
  if (!hostOf(L).textRequest) LOG_ERR("INKAPP", "No memory for a text entry request");
  return 0;
}

const luaL_Reg kNatives[] = {{"load", l_load},
                             {"read", l_read},
                             {"write", l_write},
                             {"exists", l_exists},
                             {"remove", l_remove},
                             {"size", l_size},
                             {"append", l_append},
                             {"list", l_list},
                             {"sha256", l_sha256},
                             {"crc32", l_crc32},
                             {"random", l_random},
                             {"base64_encode", l_base64Encode},
                             {"base64_decode", l_base64Decode},
                             {"json_decode", l_jsonDecode},
                             {"json_encode", l_jsonEncode},
                             {"measure", l_measure},
                             {"layout", l_layout},
                             {"covers", l_covers},
                             {"insets", l_insets},
                             {"ascent", l_ascent},
                             {"text", l_text},
                             {"line", l_line},
                             {"polygon", l_polygon},
                             {"decode_image", l_decodeImage},
                             {"qr", l_qr},
                             {"blit", l_blit},
                             {"charging", l_charging},
                             {"ask_text", l_askText},
                             {nullptr, nullptr}};

}  // namespace

bool start(lua_State* L, Host& host, std::string& error) {
  luaL_requiref(L, LUA_UTF8LIBNAME, luaopen_utf8, 1);
  luaL_requiref(L, LUA_COLIBNAME, luaopen_coroutine, 1);
  lua_pop(L, 2);

  lua_newtable(L);
  lua_pushlightuserdata(L, &host);
  luaL_setfuncs(L, kNatives, 1);
  const std::pair<const char*, const std::string*> dirs[] = {
      {"app_dir", &host.appDir}, {"storage_dir", &host.storageDir}, {"files_dir", &host.filesDir}};
  for (const auto& [name, dir] : dirs) {
    lua_pushstring(L, dir->c_str());
    lua_setfield(L, -2, name);
  }
  const std::pair<const char*, const char*> texts[] = {
      {"locale", I18N.getCode()}, {"str_yes", tr(STR_YES)}, {"str_no", tr(STR_NO)}};
  for (const auto& [name, value] : texts) {
    lua_pushstring(L, value);
    lua_setfield(L, -2, name);
  }
  lua_setglobal(L, "__ink");

  if (luaL_loadbufferx(L, kPrelude, sizeof(kPrelude) - 1, "=inkapp", "t") != LUA_OK ||
      lua_pcall(L, 0, 0, 0) != LUA_OK) {
    const char* message = lua_tostring(L, -1);
    error = message ? message : "Unknown Lua error";
    lua_pop(L, 1);
    return false;
  }
  return true;
}

}  // namespace ink::inkapp

#endif
