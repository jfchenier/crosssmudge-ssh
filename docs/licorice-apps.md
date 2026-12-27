# Licorice apps (InkApps)

Licorice, Xteink's own firmware, runs small Lua apps called InkApps. CrossSmudge can run some of them from their
**source folder**. This is a prototype for the X4 Classic. These apps work with buttons only and have been tried in
the simulator, a few screens each:

| App | Folder to copy | Notes |
| --- | --- | --- |
| [Home Dashboard](https://github.com/atomlabor/home-dashboard) | the whole repository | Home Assistant |
| [Lanternfall](https://github.com/avatarneil/lanternfall) | `app` | Text adventure. Press Down first to select a choice |
| [A Dark Room](https://github.com/MokuMMk/A_Dark_Room_xtapp) | the whole repository | In English; the Chinese text has no font here |
| [CrossDeck](https://github.com/dreamwa11/crossdeck-inkapp) | `app` | Cards, tarot, dice and oracles |
| [getBible](https://github.com/getbible/xtapp) | `app` | Tried offline only, with the chapter it includes. No extra fonts, lock screen or widget |
| [Alkitab](https://github.com/CloudStriker/xteink-bible-app) | `app` | Its Bible text is built with the app's own tool. The Japanese text has no font here |

Packaged `.xtapp` files, including everything in the InkApp store, are encrypted for the stock firmware and don't work.

## Installing an app

1. Copy the app's source folder, the one with `manifest.json` and `index.lua`, to
   `/.crosssmudge/applications/<name>/` on the SD card. The folder name has to stay the same between updates, because
   the app's data is stored under it.
2. Start it from **Applications**. An app that uses the network asks for permission first.

Files that an app reads from its "app folder" go in `/AppFiles/<name>/`, as on Licorice.

For Home Dashboard, use `homedash` as the folder name and put this in `/AppFiles/homedash/homeassistant.txt`:

```
url = http://your-home-assistant:8123
token = your-long-lived-access-token
```

The app keeps the token, or the sign-in key when you sign in with a user name, in
`/.smudge/saved_data/homedash/`. Both places are plain files, so anyone holding the SD card can read them.

## What is supported

| Area | Supported |
| --- | --- |
| Callbacks | `on_load`, `on_resume` (once, after `on_load`), `on_draw`, `on_input` (keys only), `on_tick`, `on_leave` |
| `g` | `size`, `clear`, `rect`, `line`, `circle`, `arc`, `polyline`, `polygon`, `text`, `text_box`, `image` (scaled, cropped, inverted, upside down) |
| `ctx` | `invalidate`, `after`, `set_tick`, `quit`, `state`, `save_state` |
| Data | `storage` and `files` (`read`, `write`, `append` (files only), `exists`, `size`, `list`, `remove`), `package` (`read`, `open_text`, `image`, `exists`, `size`), `json`, `base64`, `hex`, `url`, `hash` (`sha256`, `hmac_sha256`, `crc32`), `random` |
| Network | `net:request` with GET and POST, one at a time, bodies up to 128 KB, response headers, `save` to a file |
| Other | `clock`, `device`, `screen`, `fonts` (with `layout`), `i18n`, `input:text`, `dialog` (`confirm`, `toast`), `image:decode` (JPEG, PNG), `qr`, `log`, `require` |

Anything else is missing, so an app that needs it stops with an error that names what it called. The larger gaps are
`ctx.ui`, `ctx.layers`, `ctx.reader`, `input:edit`, touch and lock screens. An app whose manifest lists
`requires`, or an `api` other than 2.x, is refused.

Differences to know about:

- Lua is 5.4 here and 5.5 on Licorice.
- A key's `down` and `up` events arrive together, when the button is released.
- Text uses CrossSmudge's fonts, so widths differ slightly, `italic` is drawn upright, and Chinese and Japanese
  characters show as question marks. Large sizes are scaled up from the largest built-in font.
- The Wi-Fi screen opens for an app's first request, and again only after a key press.

## How it works

`src/activities/apps/lua/InkAppPrelude.inc` is a Lua program that builds `ctx` and `g` on top of `smudge.*`, `http` and
`wifi`, and `InkApp.cpp` adds the few native functions it needs. The app runs in its own environment and sees only the
Licorice API. The feature is compiled in with `CROSSSMUDGE_APP_CAP_INKAPP` and needs PSRAM.
