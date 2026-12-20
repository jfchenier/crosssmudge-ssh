# Key Test

Test app for the `keyboard` Lua module (API v3). Declares the `keyboard`
permission, so while it is open, bytes typed over USB serial become key
events instead of file-transfer commands.

Typing from a computer: `pio device monitor --eol CR` (or any serial
terminal at 115200). From a phone: a USB serial terminal app on the pogo
adapter.

## The keyboard module

```lua
keyboard.on_key(function(ev)
  -- ev.key: "char", "enter", "backspace", "tab", "escape", "up", "down",
  --         "left", "right", "home", "end", "page_up", "page_down",
  --         "insert", "delete", "f1".."f12"
  -- ev.char: UTF-8 text for "char" ("\n" for enter, "\t" for tab)
  -- ev.ctrl, ev.alt, ev.shift: booleans; ev.modifiers: bitmask (1 shift, 2 alt, 4 ctrl)
  -- ev.is_repeat: boolean
end)
keyboard.is_connected()  -- any keyboard source available
keyboard.sources()       -- { serial = bool, ble = bool }
keyboard.layout()        -- "us" for now
```

A global `on_key(ev)` works too when no handler is registered.
`smudge.has_feature("keyboard")` is true only for apps with the permission.

## Simulator check

```
pio run -e x4-classic-simulator
CROSSPOINT_SIM_SD=/path/to/fs CROSSSMUDGE_SIMULATOR_KEYTEST_APP=/.crosssmudge/applications/keytest \
CROSSSMUDGE_SIMULATOR_KEYTEST_OUT=/tmp/keytest.pgm SDL_VIDEODRIVER=dummy \
  .pio/build/x4-classic-simulator/program
```
