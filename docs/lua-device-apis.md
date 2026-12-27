# Lua device APIs: keyboard, network, clipboard

These modules extend the `smudge.*` API in [apps/README.md](../apps/README.md).
An app gets a module only when its `manifest.json` asks for it in
`permissions`, so a game can't read your clipboard or talk to the network
unless it says so up front:

```json
{
  "id": "netcat",
  "min_api": 6,
  "permissions": ["network", "keyboard"]
}
```

| Permission | Globals | API version |
| --- | --- | --- |
| `keyboard` | `keyboard` | 3 |
| `network` | `http`, `wifi` (4), `net` (6) | 4, 6 |
| `clipboard` | `clipboard` | 5 |

The first time an app runs, and again after an update that asks for more, the
device lists what the app asks for and waits for **Allow** (Confirm) or
**Deny** (Back) before any of the app's code runs. Answers are kept in
`/.crosssmudge/app-permissions.json`; remove an app's entry to be asked again.

Set `min_api` to the highest version you use. `smudge.has_feature(name)`
returns true for `"keyboard"`, `"network"`, `"net"` and `"clipboard"` when the
module is there.

## keyboard

Keys from a Bluetooth LE keyboard ([ble-keyboard.md](ble-keyboard.md)) or from
a terminal on USB serial. While an app with this permission runs, typing goes
to the app instead of the reader.

| Function | Returns |
| --- | --- |
| `keyboard.on_key(fn)` | Set the key handler (`nil` removes it). A global `on_key(ev)` works too. |
| `keyboard.is_connected()` | true when any keyboard source is connected |
| `keyboard.sources()` | `{ serial = bool, ble = bool }` |
| `keyboard.layout()` | BLE layout id, e.g. `"us"` or `"fr-ca"` |

The handler gets one table per key press:

```lua
{ key = "char", char = "é", ctrl = false, alt = false, shift = false }
```

`key` is `char`, `enter`, `backspace`, `tab`, `escape`, `up`, `down`, `left`,
`right`, `home`, `end`, `page_up`, `page_down`, `insert`, `delete` or
`f1`…`f12`. `char` is set for `char` keys (UTF-8).

## http and wifi

| Function | Notes |
| --- | --- |
| `http.get(url, [opts], fn)` | Returns true when queued, or false and a reason (`"busy"`). |
| `http.post(url, body, [opts], fn)` | Same, with a request body. |
| `http.busy()` | One request runs at a time. |
| `wifi.is_connected()` | |
| `wifi.connect()` | Opens the Wi-Fi screen; `on_wifi(connected)` is called after it closes. |

`opts` is `{ headers = { Name = "value" }, max_size = bytes, timeout_ms = ms }`
(16 KB and 15 s by default, at most 128 KB and 60 s). The callback gets
`{ ok, status, headers, body, truncated, error }`, with header names in lower
case. HTTPS checks certificates against
the ESP-IDF bundle and never falls back to HTTP.

## net (TCP)

Plain TCP connections, for line protocols, chat, MUDs, MQTT over TCP and the
like. Nothing blocks: connecting happens in the background and data is moved
between the socket and buffers every loop. There is no TLS; use `http` for
HTTPS.

| Function | Returns |
| --- | --- |
| `net.connect(host, port, [opts])` | A socket, or `nil` and a reason. `opts.timeout_ms` (default 10 s, at most 30 s). |
| `sock:send(data)` | true, or `nil` and a reason. Up to 16 KB can wait to be sent. |
| `sock:receive([max])` | What has arrived (may be `""`), or `nil` and a reason once the connection has ended and nothing is left. |
| `sock:available()` | Bytes waiting to be read. |
| `sock:status()` | `"connecting"`, `"open"`, `"closed"` or `"error"`, plus the reason when there is one. |
| `sock:close()` | |
| `net.max_sockets` | 2 per device |

Events arrive through a global `on_net(sock, event, info)`:

| event | When |
| --- | --- |
| `"open"` | The connection is up. |
| `"data"` | More bytes arrived; `info` is the number waiting. Call `sock:receive()`. |
| `"closed"` | The server closed the connection, after everything it sent was read. |
| `"error"` | Connecting or sending failed; `info` says why. |

At most 16 KB is buffered per direction. When the app doesn't read, the device
stops reading too and TCP slows the sender down. Sockets are closed when the
app exits.

```lua
local sock = net.connect("tcpbin.com", 4242)

function on_net(s, event, info)
  if event == "open" then
    s:send("hello\r\n")
  elseif event == "data" then
    smudge.log(s:receive())
  else
    smudge.log(event .. ": " .. tostring(info))
  end
end
```

[apps/netcat](../apps/netcat/main.lua) is a complete example.

## clipboard

The device-wide clipboard, shared with the SSH terminal's copy and paste
([ssh-terminal.md](ssh-terminal.md#copy-and-paste)). It is stored in
`/.crosssmudge/clipboard.txt`, up to 16 KB.

| Function | Returns |
| --- | --- |
| `clipboard.get()` | The text (`""` when empty) |
| `clipboard.set(text)` | true when saved |
