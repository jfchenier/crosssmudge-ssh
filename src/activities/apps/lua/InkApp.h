#pragma once

#include <cstddef>
#include <memory>
#include <string>

struct lua_State;
class GfxRenderer;

// Runs apps written for Xteink's Licorice firmware ("InkApps") from their
// source folder: manifest.json with an "app_id" and "api", plus index.lua.
//
// InkAppPrelude.inc is a small Lua program that offers the app the ctx and g
// objects it expects and turns our callbacks (on_draw, on_button, ...) into
// Licorice's (on_draw(ctx, g), on_input(ctx, event), ...). It is built on the
// smudge, http and wifi modules plus the natives registered here. The app runs
// in an environment of its own and sees none of those.
//
// Packaged .xtapp files are encrypted for the stock firmware and are not
// supported. docs/licorice-apps.md lists what is.

// Needs PSRAM: an app's source and data don't fit beside the C3's framebuffer.
#if CROSSSMUDGE_APP_CAP_INKAPP || defined(SIMULATOR)
#define CROSSSMUDGE_HAS_INKAPP 1
#else
#define CROSSSMUDGE_HAS_INKAPP 0
#endif

namespace ink::inkapp {

struct TextRequest {
  std::string title;
  std::string text;
  bool secret = false;
  size_t maxBytes = 0;
};

struct Host {
  GfxRenderer& renderer;
  std::string appDir;      // the app's source folder
  std::string storageDir;  // ctx.storage, private to the app
  std::string filesDir;    // ctx.files, the folder the user puts files in
  std::unique_ptr<TextRequest> textRequest;
};

#if CROSSSMUDGE_HAS_INKAPP
// Registers the natives, then runs the prelude, which loads the app.
// host must outlive the Lua state. On failure returns false and sets error.
bool start(lua_State* L, Host& host, std::string& error);
#else
inline bool start(lua_State*, Host&, std::string& error) {
  error = "Licorice apps need a reader with more memory.";
  return false;
}
#endif

}  // namespace ink::inkapp
