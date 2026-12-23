# Today's Paper

One Home entry that opens today's edition of a newspaper or digest, such as a
[Dayfold](https://github.com/JonathanLemes/dayfold) edition, and deletes old ones. If today's edition isn't on
the card, the same press downloads the newest one and opens it.

Downloads go through a plugin catalog, such as the
[Dayfold plugin](https://github.com/jfchenier/dayfold-crosspoint-plugin) below. Any plugin catalog whose entries
carry a `YYYY-MM-DD` date in their title or id works the same way. You can also copy editions to the folder
yourself.

The X3/X4 (ESP32-C3) image has no room for the download: there Today's Paper opens the newest edition already on
the card, whatever its date, or the Plugins list when the folder is empty.

## Set it up

With the Dayfold plugin, keep **Today's Paper** ticked on its card when you save (see
[Dayfold plugin](#dayfold-plugin)); it writes the file below for you. Otherwise create
`/.crosssmudge/daily-paper.json` on the SD card:

```json
{
  "folder": "/News",
  "keep": 7,
  "plugin": "dayfold"
}
```

| Key | Default | Meaning |
| --- | --- | --- |
| `folder` | `/News` | Where editions are kept. Use the same folder the plugin downloads to. |
| `name` | none | Optional start of the file names to use, case ignored. Without it, every dated file in the folder counts. If you set it, it must match the start of the titles in the plugin's catalog, or downloaded editions aren't found again. |
| `keep` | `7` | Editions to keep, the newest included. `0` keeps them all. Without `name`, only editions that Today's Paper downloaded itself count and are deleted. On the X3/X4, which can't download, `keep` therefore needs `name`. |
| `plugin` | `dayfold` | Plugin that downloads the newest edition when today's isn't on the card. `""` never downloads: the newest edition on the card opens whatever its date. |

A **Today's Paper** entry appears at the top of the Home menu once the file exists. An older file with
`url`, `username` or `password` still works; those keys are ignored now.

## What a press does

1. The folder is checked for editions: EPUB, XTC, TXT or Markdown files whose name starts with `name`
   and contains a date written `YYYY-MM-DD`, such as `Dayfold _ 2026-12-21 _ Nº 5.epub`.
2. Editions beyond `keep` are deleted, oldest first by that date, with their reading cache and their
   Recent Books entry. Without `name`, only editions Today's Paper downloaded itself are deleted, so your own
   books in the folder are safe even with a date in their name. Editions you copied, picked in the plugin's
   catalog, or downloaded with older firmware stay until you delete them. To have those cleaned up too, set
   `name`. Files without a date, other file types and partial downloads are never touched.
3. When the newest edition carries today's date, it opens. Today comes from the clock and the time zone in
   Settings. On a device without a clock, or with `"plugin": ""`, the newest edition opens whatever its date.
4. Otherwise the reader restarts into its network mode, connects to Wi-Fi and reads the plugin's catalog. The
   screen shows only the progress, never the plugin list or the catalog.
5. The catalog entry with the newest date is picked. If that edition is already in the folder, it opens.
   Otherwise it downloads, and the reader restarts into it.

Back or Cancel goes Home. If no catalog entry has a date, the catalog list shows so you can pick one. If the
plugin isn't installed or its `device.json` is missing or damaged, the Plugins list shows instead.

If `daily-paper.json` can't be read or is empty, the newest edition in `/News` still opens, and nothing is
deleted.

## Dayfold plugin

The [Dayfold plugin](https://github.com/jfchenier/dayfold-crosspoint-plugin) lists the editions on your Dayfold
server through its OPDS feed (`/opds`, the last 30 editions) and downloads the one you pick to `/News`.

1. Enable **Settings > System > Plugins**.
2. Install **Dayfold** from **Home > Plugins > Plugin Hub**, or copy the contents of the repo's
   `dayfold.crosspoint-plugin/` folder to `/plugins/dayfold/` on the SD card.
3. Open **Home > File Transfer > Join a Network**, open the reader's address in a browser, and fill in the
   **Dayfold** card on the Settings page: your server address (for example `https://dayfold.example.com`),
   the feed token from Dayfold's Distribution settings, and the download folder.
   Leave **Today's Paper** ticked to add it to the Home menu.
4. On the reader, go Home and press **Today's Paper**.

To read an older edition, open **Home > Plugins > Dayfold** and pick it. Editions are listed by title, so the
newest is at the bottom.

To update the plugin by hand, delete the old files in `/plugins/dayfold/` before uploading the new ones: the web
page doesn't replace existing files. Keep `config.json` and `token.json`. Check that the uploaded names and
sizes match the originals.

The token is saved in `/plugins/dayfold/token.json` and travels in the feed links, so anyone with the SD card
can read it.

## When it fails

A failed list or download ends with the reason in brackets:

| Shown | Meaning |
| --- | --- |
| `(HTTP 401)`, `(HTTP 403)` | The server refused the token for a download. When it refuses the list, the reader asks you to set up the token instead. |
| `(HTTP 302)` | The address redirects to another server, often a sign-in page. Use an address that reaches the feed directly. |
| `(HTTP 404)` | The server doesn't have that feed or edition. |
| `(code -2)` | No connection to the server. |
| `(code n, N KB free)` | The download failed without an HTTP error; N is the free internal memory. |

## Check on hardware

- Delete today's edition from `/News` and press **Today's Paper**: it downloads and opens. Press it again: it
  opens at once.
- Serial log lines start with `[PAPER]`: `Deleted /News/...` for each old edition, `No edition for today` before
  the restart, then `Downloading the ... edition` and `Opening ...`.
- Plugin catalog lines start with `[PCAT]`.
