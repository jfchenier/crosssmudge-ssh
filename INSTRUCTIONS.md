# Set up this PC as an SSH server for the Xteink X4 (CrossSmudge SSH firmware)

You are a Claude agent running on the owner's PC. Your job is to set up this PC
so the owner can SSH into it from their Xteink X4 Classic e-reader, and to put
the files the X4 needs on its SD card over Wi-Fi.

The X4 runs the CrossSmudge SSH firmware (github.com/jfchenier/crosssmudge-ssh).
Its SSH Terminal reads its hosts from the SD card and logs in with a device key
that the X4 generates itself. The X4's built-in web file manager is how you
read and write its SD card.

Work through the steps in order. Tell the owner what you are about to do before
each step that changes this PC, and wait for their answer where a step says
**Ask**.

## First setup or update?

Check first whether this PC was already set up by an earlier run of this kit:
an `xteink` account exists and its `~/.ssh/authorized_keys` has a line ending
in `crosssmudge` (the X4's key comment).

- **First setup:** do every step.
- **Update** (the owner flashed new firmware): steps 5 and 6 are mostly done.
  Still do steps 1-4. If the X4's public key from step 4 differs from the
  `crosssmudge` line in `authorized_keys`, the X4 made a new key (flashing the
  full image erases its internal flash). In that case, replace the old line
  with the new one, keeping the same options. Never keep both. Re-upload the
  font only if it is missing or its size differs. Keep `hosts.json` unless an
  address changed.

## How the owner uses this server

This is the setup the owner chose. Keep to it, and **ask** before changing
any of it:

- The X4 logs in to a limited `xteink` account, never an admin account. Its
  key line turns off agent, port and X11 forwarding.
- From that shell the owner runs `su - <their admin account>` and types that
  account's password. They run Claude Code in tmux there.
- The SSH server accepts keys only. Password login is off and must stay off.
  Don't turn it on, not even "just to test".
- The X4's key is protected by a passphrase typed on the X4 (firmware with
  "SSH: encrypt the device key with a passphrase"). Only its public half ever
  leaves the X4.

Check that `su` works from the `xteink` account. Some systems allow `su` only
for members of the `wheel` or `sudo` group (`pam_wheel` in
`/etc/pam.d/su`). If it doesn't work, tell the owner what you found and
**ask** before changing PAM or group membership.

## Ground rules

- Only touch these paths on the X4's SD card: `/.crosssmudge/ssh/`,
  `/.crosssmudge/fonts/` and `/.crosssmudge/keyboard/`. Never delete anything
  else on the card.
- Before you replace a file on the X4, download it first and keep the copy in
  this folder under `backup/`.
- The X4's SSH key is protected by a passphrase on the device, but treat it
  as a device that can be lost: its login must use a dedicated, limited
  account on this PC, never an administrator or root.
- Keep the SSH server reachable on the local network only. Don't add router
  port forwards and don't open firewall rules to the internet.
- Don't change the SSH server's global settings (password login, ciphers and
  so on) beyond turning the server on, unless the owner asks.
- Never copy any private key anywhere. The only key you handle is the X4's
  **public** key.
- When you finish, put the X4's "Show Hidden Files" setting back to what it
  was (step 3).

## Files in this folder

| File | Goes to (on the X4's SD card) |
| --- | --- |
| `sd-card/.crosssmudge/fonts/terminal.cpfont` | `/.crosssmudge/fonts/terminal.cpfont` (JetBrains Mono Nerd Font, 80×20 terminal) |
| `sd-card/.crosssmudge/fonts/terminal-font-OFL.txt` | `/.crosssmudge/fonts/terminal-font-OFL.txt` (the font's licence) |
| `sd-card/.crosssmudge/keyboard/fr-ca.layout` | `/.crosssmudge/keyboard/fr-ca.layout` (Canadian French BLE keyboard layout) |

If `terminal.cpfont` is missing, build it. This needs bash, curl, tar and
python3, so on Windows use WSL or Git Bash:

```sh
git clone https://github.com/jfchenier/crosssmudge-ssh
cd crosssmudge-ssh
pip install -r lib/EpdFont/scripts/requirements.txt
scripts/build-terminal-font.sh            # writes build/terminal-font/terminal.cpfont
```

## 1. What the owner does on the X4 first

Ask the owner to do these steps on the X4 and to tell you when they're done:

1. Flash the latest firmware if needed, and connect the X4 to the same Wi-Fi
   network as this PC.
2. Open **Applications → SSH Terminal → Show device key** once. With a new
   firmware this asks for a passphrase twice (a keyboard is needed), then
   creates the X4's key and writes its public half to
   `/.crosssmudge/ssh/id_ed25519.pub`. If the screen says the key has no
   passphrase yet, press **Protect** to add one. Press Back to leave.
3. Open **File Transfer** and start the web server on the same Wi-Fi network
   (not hotspot mode). Leave this screen open until you're done. Ask the owner
   for the address it shows, for example `http://192.168.1.57/`.

In the commands below, `DEV` is that address without the trailing slash, for
example `http://192.168.1.57`. Try `http://crosspoint.local` if the owner
can't read the address.

## 2. Check you can reach the X4

```sh
curl -s "$DEV/api/status"
```

You should get JSON with `"ip"` and `"mode": "STA"`. Note the X4's IP; this
PC must be on the same network. If it doesn't answer, check that both devices
are on the same Wi-Fi and that File Transfer is still open on the X4.

## 3. Turn on access to hidden folders, temporarily

Everything goes under `/.crosssmudge`. The web server refuses dot-folders
unless the X4's "Show Hidden Files" setting is on. Read the current value
first, so you can put it back at the end:

```sh
curl -s "$DEV/api/settings" | python3 -c "import sys,json; print([s for s in json.load(sys.stdin) if s['key']=='showHiddenFiles'])"
curl -s -X POST -H "Content-Type: application/json" -d '{"showHiddenFiles":1}' "$DEV/api/settings"
```

## 4. Get the X4's public key

```sh
mkdir -p backup
curl -fsS "$DEV/download?path=/.crosssmudge/ssh/id_ed25519.pub" -o x4_id_ed25519.pub
cat x4_id_ed25519.pub
```

It is one line that starts with `ssh-ed25519`. If the download fails, the
owner hasn't opened **Show device key** yet; go back to step 1.

## 5. Turn on the SSH server on this PC

Find this PC's OS, then **ask** the owner before you install or enable
anything.

- **Linux:** install `openssh-server` with the distro's package manager, then
  run `sudo systemctl enable --now ssh` (or `sshd`, depending on the distro).
- **macOS:** System Settings → General → Sharing → Remote Login (on), or run
  `sudo systemsetup -setremotelogin on`.
- **Windows 10/11:** in an elevated PowerShell, run
  `Add-WindowsCapability -Online -Name OpenSSH.Server~~~~0.0.1.0`, then
  `Start-Service sshd` and `Set-Service sshd -StartupType Automatic`. The
  installer adds a firewall rule for port 22. Check that it applies only to
  Private networks.

Check that it is listening by running `ssh-keyscan -t ed25519 localhost` from
this PC.

## 6. Create the login account and install the key

Use the `xteink` account. If it doesn't exist yet, **ask** before creating it
as a standard, non-admin account. Give it a password the owner chooses, for
local use only (SSH password login stays off), or leave it locked.

Add the X4's key to that account's `~/.ssh/authorized_keys`, with options
that block forwarding:

```
no-agent-forwarding,no-port-forwarding,no-X11-forwarding ssh-ed25519 AAAA... crosssmudge
```

Use the exact key line from `x4_id_ed25519.pub` after the options.

- **Linux and macOS:** set the permissions to `chmod 700 ~/.ssh` and
  `chmod 600 ~/.ssh/authorized_keys`, and make the account the owner of both.
- **Windows:** use `C:\Users\<account>\.ssh\authorized_keys` for a standard
  account. If the account is an administrator, OpenSSH reads only
  `C:\ProgramData\ssh\administrators_authorized_keys`. That's one more reason
  to use a standard account.

Check that the server accepts keys and still refuses passwords. As root, run
`sshd -T | grep -Ei "pubkeyauthentication|passwordauthentication|kbdinteractive"`.
It should show `pubkeyauthentication yes` and the other two `no`. If password
login is on, tell the owner; don't change it without asking.

## 7. Write hosts.json on the X4

This PC needs an address the X4 can reach. Use this PC's LAN IPv4 address on
the same subnet as the X4's IP from step 2. Suggest that the owner reserve
that address in their router's DHCP settings so it doesn't change.

Back up any existing file first:

```sh
curl -fsS "$DEV/download?path=/.crosssmudge/ssh/hosts.json" -o backup/hosts.json || echo "no hosts.json yet"
```

`hosts.json` is a JSON array. If a backup exists, keep its entries and add
this PC to them; don't remove the owner's other hosts:

```json
[
  {"name": "My PC", "host": "192.168.1.20", "port": 22, "user": "xteink"}
]
```

Then upload the file. The commands that fail are fine when the folder or file
already exists or is missing:

```sh
curl -s -X POST -d "name=.crosssmudge&path=/" "$DEV/mkdir"
curl -s -X POST -d "name=ssh&path=/.crosssmudge" "$DEV/mkdir"
curl -s -X POST -d "path=/.crosssmudge/ssh/hosts.json" "$DEV/delete"
curl -s -X POST -F "file=@hosts.json" "$DEV/upload?path=/.crosssmudge/ssh"
```

## 8. Upload the Nerd Font, plus the French layout if wanted

```sh
curl -s -X POST -d "name=fonts&path=/.crosssmudge" "$DEV/mkdir"
curl -s -X POST -d "path=/.crosssmudge/fonts/terminal.cpfont" "$DEV/delete"
curl -s -X POST -F "file=@sd-card/.crosssmudge/fonts/terminal.cpfont" "$DEV/upload?path=/.crosssmudge/fonts"
curl -s -X POST -F "file=@sd-card/.crosssmudge/fonts/terminal-font-OFL.txt" "$DEV/upload?path=/.crosssmudge/fonts"
```

The font is about 1.1 MB, and the upload can take a minute over Wi-Fi.

**Ask** the owner whether they use a Canadian French keyboard. If they do:

```sh
curl -s -X POST -d "name=keyboard&path=/.crosssmudge" "$DEV/mkdir"
curl -s -X POST -F "file=@sd-card/.crosssmudge/keyboard/fr-ca.layout" "$DEV/upload?path=/.crosssmudge/keyboard"
```

## 9. Check, then put the setting back

```sh
curl -s "$DEV/api/files?path=/.crosssmudge/ssh"
curl -s "$DEV/api/files?path=/.crosssmudge/fonts"
```

Check that `hosts.json`, `terminal.cpfont` and the licence are listed and that
the font's size matches the local file. Then restore the setting to the value
you read in step 3 (shown here for `0`):

```sh
curl -s -X POST -H "Content-Type: application/json" -d '{"showHiddenFiles":0}' "$DEV/api/settings"
```

## 10. Hand back to the owner

Show the owner this PC's SSH host key fingerprint:

- **Linux and macOS:** `ssh-keygen -lf /etc/ssh/ssh_host_ed25519_key.pub`
- **Windows:** `ssh-keygen -lf C:\ProgramData\ssh\ssh_host_ed25519_key.pub`

Then tell them to:

1. Leave File Transfer on the X4.
2. Open **Applications → SSH Terminal** and pick "My PC".
3. On the first connection the X4 shows the server's fingerprint and saves it.
   Check that it matches the fingerprint above.
4. The X4 asks for its key passphrase the first time it connects after SSH
   Terminal is opened. If it then can't log in, ask the owner to tell you.
   Check the `xteink` line in `authorized_keys` against the X4's current
   `id_ed25519.pub`, then check the server's auth log (`journalctl -u ssh`
   or `/var/log/auth.log`).
5. From the `xteink` shell, run `su - <admin>`, then `tmux` and `claude`.

Useful for the owner:
- On the X4, hold Left for copy mode and hold Confirm to paste.
- The terminal reports itself as `xterm`, 80×20 with the Nerd Font. Prompts
  like Starship or oh-my-posh show their icons.
- Lines copied in tmux can also reach the X4's clipboard, so the owner can
  paste them on the device. This needs `set -g set-clipboard on` in the
  admin account's `~/.tmux.conf`. **Ask** before you add it.
- In SSH Terminal, Show device key → Change changes the passphrase. The
  public key stays the same, so nothing changes on this server.

To revoke the X4's access later, delete its line from `authorized_keys`, or
remove the `xteink` account.

Finish with a short summary for the owner covering:
- whether this was a first setup or an update, and whether the key line
  changed
- the account used
- this PC's IP
- what you installed or enabled
- the files you uploaded
- where the backups are
