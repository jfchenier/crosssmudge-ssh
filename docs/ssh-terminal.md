# SSH Terminal (X4 Classic)

Built into the `x4-classic` firmware (`CROSSSMUDGE_APP_CAP_SSH`). Open
**Applications → SSH Terminal**.

## Setup

1. Create `/.crosssmudge/ssh/hosts.json` on the SD card:

   ```json
   [{"name": "Home server", "host": "192.168.1.10", "port": 22, "user": "me"}]
   ```

2. Open SSH Terminal → **Show device key**. The first time, the device
   generates an ed25519 key (kept in internal flash, NVS) and shows the
   public key. The same line is written to `/.crosssmudge/ssh/id_ed25519.pub`.
   Append it to `~/.ssh/authorized_keys` on the server. Use a dedicated
   account with limited rights: anyone with USB access to the device can
   read the private key.
3. Pick the host. Wi-Fi comes up if needed (saved networks connect on
   their own).

If key login is refused, press Enter on the closed session to type a
password instead.

## Host keys

Trust on first use: the first fingerprint seen for `host:port` is saved to
`/.crosssmudge/ssh/known_hosts` and shown in the terminal. A different key
later is refused. If the server was really reinstalled, delete its line
from that file.

## Typing

Any keyboard source works: a paired Bluetooth LE keyboard (see
[ble-keyboard.md](ble-keyboard.md)) or USB serial (`pio device monitor --eol CR`,
or a USB serial app on a phone through the pogo adapter). Arrows, Ctrl, Alt, Esc, Tab, Home/End, PgUp/PgDn and F1-F12 are
sent as xterm sequences.

## Buttons

| Button | Action |
| --- | --- |
| Up / Page back | Scroll back through history |
| Down / Page forward | Scroll forward to the live screen |
| Confirm | Enter (reconnect when the session has ended) |
| Back | Esc (leave when the session has ended) |
| Left | Full refresh, clears ghosting |
| Left, held | Copy mode |
| Confirm, held | Paste the clipboard |
| Right, twice | Disconnect |

## Copy and paste

The clipboard is one text file on the SD card, `/.crosssmudge/clipboard.txt`
(16 KB at most), so it survives reboots and you can also edit it from a
computer.

**Copy.** Hold Left, or press Ctrl+Shift+C on a keyboard, to enter copy mode.
The screen stops following output and a box cursor appears.

| Key | Action |
| --- | --- |
| Arrows, h j k l | Move (Up/Down go into the scrollback) |
| Ctrl+Left / Ctrl+Right | Move 8 columns |
| PgUp / PgDn, Home / End | Move a page, go to line start / end |
| Space or v | Set the start of the selection |
| Enter | First press sets the start, second press copies |
| y | Copy the selection (the cursor line if nothing is marked) |
| Esc | Clear the selection, then leave |
| q, Ctrl+Shift+C | Leave |

On the device buttons, Up/Down/Left/Right move, Confirm is Enter and Back is
Esc. The selection is shown inverted and runs from the start to the cursor
across lines, like a terminal mouse selection. Trailing blanks are trimmed.

**Paste.** Hold Confirm, or press Ctrl+Shift+V. Line breaks are sent as Enter
and other control characters are dropped. When the remote program has turned
on bracketed paste (bash, zsh, vim and tmux do), the text is wrapped so that a
pasted command is not run until you press Enter.

**From the server.** Programs that copy with OSC 52 (tmux with
`set -g set-clipboard on`, vim with the osc52 plugin, `printf '\e]52;c;%s\a'
"$(base64 <<<text)"`) set the clipboard. Reading the clipboard back with OSC 52
is refused so a server can't see what you copied.

**Lua apps.** Apps that list `"clipboard"` in their manifest permissions get
`clipboard.get()` and `clipboard.set(text)` (API version 5,
`has_feature("clipboard")`).

## Nerd Font

The terminal uses a monospace Nerd Font from the SD card when it finds
`/.crosssmudge/fonts/terminal.cpfont`, so prompts like Starship, Powerlevel10k
or oh-my-posh show their icons, Powerline arrows, box drawing and braille
graphs. Without the file it falls back to the built-in font.

Build the file with:

```sh
pip install -r lib/EpdFont/scripts/requirements.txt
scripts/build-terminal-font.sh            # JetBrains Mono Nerd Font, size 8
scripts/build-terminal-font.sh out Hack 8 # any Nerd Fonts release name
```

Copy `build/terminal-font/terminal.cpfont` to `/.crosssmudge/fonts/` on the SD
card (USB, the web file manager or the serial transfer). Size 8 gives 10 px
cells, which is 80×20 in landscape; size 9 gives about 71 columns. The font
keeps its own licence (OFL-1.1 for JetBrains Mono), copied next to it.

Icons are one cell wide (the "Mono" build of each Nerd Font). Emoji and CJK
wide characters are not supported.

## Limits

- 80×20 characters in landscape with the Nerd Font, 80×22 with the built-in
  font. The built-in font is not monospace, so wide glyphs (M, W, @) overlap
  slightly.
- No colours. Bold, underline and inverse are shown.
- The screen updates at most about 8 times a second and does a full refresh
  every 40 updates.
