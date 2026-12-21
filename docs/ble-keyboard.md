# Bluetooth keyboard (X4 Classic)

The X4 Classic can use a Bluetooth LE keyboard for the SSH Terminal and for
Lua apps that ask for the `keyboard` permission. It uses the freeink-sdk BLE
HID host (NimBLE, central role).

Only **Bluetooth Low Energy** keyboards work. The ESP32-S3 has no Bluetooth
Classic radio, so a keyboard that only does Classic will not show up. Look for
"BLE", "Bluetooth 5.x LE" or "Bluetooth Low Energy" in its specs.

## First install: one USB flash

This build needs bigger app partitions (two 7.9 MB slots instead of 6.25 MB;
the unused spiffs area is gone),
so going from a stock or older layout needs one flash over USB with the new
partition table:

```sh
esptool.py --chip esp32s3 write_flash \
  0x0 bootloader.bin 0x8000 partitions.bin 0x10000 firmware.bin
```

With PlatformIO, `pio run -e x4-classic -t upload` does the same. Settings,
Wi-Fi, the SSH key and keyboard pairings live in NVS, which keeps its place,
so they survive. After this, OTA updates work as usual.

## Pairing

1. Open **Applications → Bluetooth Keyboard**.
2. Select **Pair a keyboard**. Put the keyboard in pairing mode (often by
   holding a Bluetooth or Fn key until a light blinks).
3. Select it in the list (keyboards are marked `[keyboard]`).
4. If the screen shows a 6-digit code, type it on the keyboard and press Enter.

Up to 4 keyboards are remembered. Select a paired keyboard and press Confirm
twice to forget it. The box at the bottom of the screen shows what you type,
to check the layout.

## When the radio is on

To save battery and RAM, Bluetooth only runs:

- while the Bluetooth Keyboard screen is open, and
- while an app that takes keys is open (SSH Terminal, Lua apps with the
  `keyboard` permission), if a keyboard has been paired.

The keyboard reconnects by itself when such an app opens; give it a few
seconds after waking the device. In the reader and on the home screen the
radio is off.

## Layouts

Select the **Layout** line to switch between layouts. US English (`us`) is
built in. Other layouts are files on the SD card; ready-made ones are in
[keyboard-layouts/](keyboard-layouts/):

| File | Layout |
| --- | --- |
| `fr-ca.layout` | Canadian French (the Windows/Linux "Canadian French" layout): é on the `/` key, dead ^ ¸ ¨ \` ´, « » on the key left of Z, AltGr symbols |

Copy the file to `/.crosssmudge/keyboard/` (USB, the web file manager or the
serial transfer) and it shows up in the list.

The choice is saved in `/.crosssmudge/keyboard/keyboard.conf`. Lua apps can
read it with `keyboard.layout()`.

### Custom layouts

Put a `<id>.layout` file in `/.crosssmudge/keyboard/` on the SD card. It shows
up in the list, and a file named `us.layout` replaces the
built-in one. The format is UTF-8 text, one key per line:

```
# Lines starting with # are comments.
name: My layout
altgr: yes
# usage  plain  shift  altgr  shift+altgr
04       a      A
1F       2      "      @
2F       dead:^ dead:^ [
2C       space  space  U+00A0
```

- `usage` is the USB HID usage id in hex (04 = A … 1D = Z, 1E = 1 … 27 = 0,
  2C = space, 2D-38 = punctuation, 64 = the extra key left of Z on ISO
  keyboards). See the HID Usage Tables, keyboard page 0x07.
- Each field is a single character, `space`, `none`, `U+XXXX`, or
  `dead:<accent>` with one of ^ ¨ \` ´ ¸ ~ ˚.
- `altgr: yes` makes right Alt choose levels 3 and 4. Without it, right Alt
  is Alt.

Enter, Esc, Backspace, Tab, arrows, Home/End, PgUp/PgDn, Insert/Delete,
F1–F12 and the keypad never come from the layout, so every layout has them.
Ctrl combinations use the letter on the key, or the US character for keys
that are not plain ASCII (Ctrl+[ is still Esc in the terminal).

## Limits

- Holding a key does not repeat it yet: freeink-sdk treats a key with no new
  report for 150 ms as released (for page-turner remotes), and keyboards send
  nothing while a key is held.
- Caps Lock works on letter keys (the keyboard's Caps Lock light does not
  change). The SSH terminal shows CAPS in its status bar while it is on.
- One keyboard is connected at a time.
