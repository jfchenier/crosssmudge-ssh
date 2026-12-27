# Licorice apps (InkApps)

Licorice, Xteink's own firmware, runs small Lua apps called InkApps. CrossSmudge can run some of them from their
**source folder**. This is a prototype for the X4 Classic, tested in the simulator with one app,
[Home Dashboard](https://github.com/atomlabor/home-dashboard) for Home Assistant.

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
| `g` | `size`, `clear`, `rect`, `line`, `circle`, `polyline`, `polygon`, `text`, `image` |
| `ctx` | `invalidate`, `after`, `set_tick`, `quit`, `state`, `save_state` |
| Data | `storage` and `files` (`read`, `write`, `exists`, `remove`), `package` (`read`, `exists`), `json` |
| Network | `net:request` with GET and POST, one at a time, bodies up to 128 KB |
| Other | `clock`, `device`, `screen`, `fonts`, `input:text`, `image:decode` (JPEG, PNG), `log`, `require` |

Anything else is missing, so an app that needs it stops with an error that names what it called. The larger gaps are
`g:text_box`, `ctx.ui`, `ctx.layers`, `ctx.dialog`, `ctx.reader`, touch and lock screens. An app whose manifest lists
`requires`, or an `api` other than 2.x, is refused.

Differences to know about:

- Lua is 5.4 here and 5.5 on Licorice.
- A key's `down` and `up` events arrive together, when the button is released.
- Text uses CrossSmudge's fonts, so widths differ slightly. Large sizes are scaled up from the largest built-in font.
- The Wi-Fi screen opens for an app's first request, and again only after a key press.

## How it works

`src/activities/apps/lua/InkAppPrelude.inc` is a Lua program that builds `ctx` and `g` on top of `smudge.*`, `http` and
`wifi`, and `InkApp.cpp` adds the few native functions it needs. The app runs in its own environment and sees only the
Licorice API. The feature is compiled in with `CROSSSMUDGE_APP_CAP_INKAPP` and needs PSRAM.
