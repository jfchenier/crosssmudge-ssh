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

Any keyboard source works: today USB serial (`pio device monitor --eol CR`,
or a USB serial app on a phone through the pogo adapter), later a BLE
keyboard. Arrows, Ctrl, Alt, Esc, Tab, Home/End, PgUp/PgDn and F1-F12 are
sent as xterm sequences.

## Buttons

| Button | Action |
| --- | --- |
| Up / Page back | Scroll back through history |
| Down / Page forward | Scroll forward to the live screen |
| Confirm | Enter (reconnect when the session has ended) |
| Back | Esc (leave when the session has ended) |
| Left | Full refresh, clears ghosting |
| Right, twice | Disconnect |

## Limits

- 80×22 characters in landscape with the small UI font. The firmware has no
  monospace font yet, so wide glyphs (M, W, @) overlap slightly.
- No colours. Bold, underline and inverse are shown.
- The screen updates at most about 8 times a second and does a full refresh
  every 40 updates.
