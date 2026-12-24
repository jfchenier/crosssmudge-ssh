# SSH Terminal (X4 Classic)

Built into the `x4-classic` firmware (`CROSSSMUDGE_APP_CAP_SSH`). Open
**Applications → SSH Terminal**.

## Setup

1. Create `/.crosssmudge/ssh/hosts.json` on the SD card:

   ```json
   [{"name": "Home server", "host": "192.168.1.10", "port": 22, "user": "me"}]
   ```

2. Open SSH Terminal → **Show device key**. The first time, the device asks
   for a passphrase (twice), generates an ed25519 key, encrypts it with the
   passphrase and keeps it in internal flash (NVS). It then shows the public
   key, which is also written to `/.crosssmudge/ssh/id_ed25519.pub`. Append
   it to `~/.ssh/authorized_keys` on the server, ideally for a dedicated
   account with limited rights.
3. Pick the host. Wi-Fi comes up if needed (saved networks connect on
   their own).

If key login is refused, press Enter on the closed session to type a
password instead.

## Device key passphrase

The private key never goes on the SD card, and in flash it is encrypted:
PBKDF2-HMAC-SHA256 (tuned to take about a second on the X4) derives an
AES-256-GCM key from the passphrase. Someone who copies the SD card, or even
reads the whole flash chip, gets nothing they can log in with unless they
also know the passphrase.

- The first connection after opening SSH Terminal asks for the passphrase.
  The decrypted key stays in RAM only. It is wiped when you leave SSH
  Terminal, when the device sleeps or restarts, and after 10 minutes without
  a session.
- After 3 wrong passphrases each new try waits longer (1 s, 2 s, 4 s … up to
  5 minutes). The count survives a restart.
- **Show device key → Change** changes the passphrase. The key itself, and so
  `authorized_keys`, stay the same.
- A key made by an older firmware has no passphrase yet. **Show device key**
  says so; press **Protect** to add one, which also deletes the
  unencrypted copy. NVS only marks a deleted entry as erased, so the old bytes
  can stay in flash until NVS reuses that page; for a clean slate, flash the
  full image (which erases NVS) and make a new key instead.
- The passphrase can't be recovered. If it is lost, the key can't be used:
  erase the flash's NVS (or reflash with the full image) to make a new one,
  then add the new public key to your servers.

A keyboard is needed to type the passphrase (Bluetooth or USB serial).

On-disk format: see `lib/SshCore/KeyVault.h`.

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

## Screen and text size

The host list has three more rows: **Screen** (Landscape, Landscape flipped,
Portrait, Portrait flipped), **Text size** (Small, Medium, Large) and
**Button hints** (On, Off). Confirm on a row steps to the next choice. With
button hints on, labels for the four front buttons are drawn along their edge
of the panel during a session, and change with the state (copy mode, a
closed session, Right pressed once). The grid is a few columns or rows
smaller to make room. During a session a keyboard can change
them too, and the server is told the new size (programs like vim and tmux
redraw to fit):

| Keys | Action |
| --- | --- |
| Ctrl+Shift+Plus | Bigger text |
| Ctrl+Shift+Minus | Smaller text |
| Ctrl+Shift+R | Rotate the screen (next orientation) |

The choice is saved in `/.crosssmudge/ssh/terminal.json`, for example
`{"orientation": "portrait", "textSize": "medium", "buttonHints": true}`.
Grid sizes with the JetBrains Mono fonts, without button hints:

| Text size | Font file | Landscape | Portrait |
| --- | --- | --- | --- |
| Small | `terminal.cpfont` | 78×19 | 46×34 |
| Medium | `terminal-medium.cpfont` | 60×15 | 35×26 |
| Large | `terminal-large.cpfont` | 52×12 | 31×22 |

The grid keeps a few pixels clear of the panel edge so the bezel hides no
text. A size whose font file is missing uses Small and says so in the status
bar.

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
`/.crosssmudge/fonts/terminal.cpfont` (and `terminal-medium.cpfont`,
`terminal-large.cpfont` for the bigger text sizes), so prompts like Starship,
Powerlevel10k or oh-my-posh show their icons, Powerline arrows, box drawing
and braille graphs. Without the file it falls back to the built-in font.

Build the file with:

```sh
pip install -r lib/EpdFont/scripts/requirements.txt
scripts/build-terminal-font.sh                   # JetBrains Mono Nerd Font, sizes 8, 10, 12
scripts/build-terminal-font.sh out Hack 8 10 12  # any Nerd Fonts release name and sizes
```

Copy the three `.cpfont` files from `build/terminal-font/` to
`/.crosssmudge/fonts/` on the SD card (USB, the web file manager or the serial
transfer). Size 8 gives 10 px cells (78 columns in landscape), 10 gives 13 px
and 12 gives 15 px. The font keeps its own licence (OFL-1.1 for JetBrains
Mono), copied next to it.

Icons are one cell wide (the "Mono" build of each Nerd Font). Emoji and CJK
wide characters are not supported.

## Limits

- The built-in font is not monospace, so wide glyphs (M, W, @) overlap
  slightly.
- Colours are one bit. A dark background colour fills the cell (text on it is
  white), white and light grey backgrounds do not; foreground colours are
  ignored for text. Powerline separators are inked in their own colour, so
  prompt segments show as black pills with rounded or pointed ends; between
  two segments of the same ink, and around light segments, the thin outline
  separator is drawn instead. Bold, underline and inverse are shown.
- Each update takes about 0.6 s on the panel, so fast typing shows up a few
  characters at a time. After 40 updates the screen does a full refresh to
  clear ghosting, as soon as you pause for 2 seconds, or after 200 updates at
  the latest.
- Wi-Fi power saving is off during a session, for faster replies, unless
  Bluetooth is on. This uses more battery.
