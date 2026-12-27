#include "activities/apps/lua/InkApp.h"

#if CROSSSMUDGE_HAS_INKAPP

#include <ArduinoJson.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <JpegToBmpConverter.h>
#include <Logging.h>
#include <PngToBmpConverter.h>
#include <Utf8.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <new>
#include <utility>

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

// decode_image(bytes, maxWidth, maxHeight) -> width, height, bits | nil
int l_decodeImage(lua_State* L) {
  const Host& host = hostOf(L);
  size_t size = 0;
  const char* bytes = luaL_checklstring(L, 1, &size);
  const int maxWidth = std::clamp(toInt(L, 2), 1, 1024);
  const int maxHeight = std::clamp(toInt(L, 3), 1, 1024);
  const bool isJpeg = size > 3 && memcmp(bytes, "\xFF\xD8\xFF", 3) == 0;
  const bool isPng = size > 4 && memcmp(bytes, "\x89PNG", 4) == 0;
  if (!isJpeg && !isPng) return 0;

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

// blit(x, y, width, height, bits, invert)
int l_blit(lua_State* L) {
  const GfxRenderer& renderer = hostOf(L).renderer;
  const int x = toInt(L, 1), y = toInt(L, 2), width = toInt(L, 3), height = toInt(L, 4);
  size_t size = 0;
  const char* bits = luaL_checklstring(L, 5, &size);
  const bool invert = lua_toboolean(L, 6);
  const int row = (width + 7) / 8;
  if (width <= 0 || height <= 0 || size < static_cast<size_t>(row) * height) return 0;
  const int endX = std::min(width, renderer.getScreenWidth() - x);
  const int endY = std::min(height, renderer.getScreenHeight() - y);
  for (int j = std::max(0, -y); j < endY; j++) {
    for (int i = std::max(0, -x); i < endX; i++) {
      const bool black = (bits[row * j + i / 8] >> (7 - i % 8)) & 1;
      renderer.drawPixel(x + i, y + j, black != invert);
    }
  }
  return 0;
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
                             {"json_decode", l_jsonDecode},
                             {"json_encode", l_jsonEncode},
                             {"measure", l_measure},
                             {"ascent", l_ascent},
                             {"text", l_text},
                             {"line", l_line},
                             {"polygon", l_polygon},
                             {"decode_image", l_decodeImage},
                             {"blit", l_blit},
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
