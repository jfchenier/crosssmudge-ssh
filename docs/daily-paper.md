# Today's Paper

One Home entry that opens the newest edition of a newspaper or digest, such as a
[Dayfold](https://github.com/JonathanLemes/dayfold) edition, and deletes old ones.

Today's Paper downloads nothing itself. Editions reach the card through a plugin catalog, such as the
[Dayfold plugin](https://github.com/jfchenier/dayfold-crosspoint-plugin) below, or by copying files to the folder. Any service that a plugin catalog can list works
the same way.

## Set it up

Create `/.crosssmudge/daily-paper.json` on the SD card:

```json
{
  "folder": "/News",
  "name": "Dayfold",
  "keep": 7,
  "plugin": "dayfold"
}
```

| Key | Default | Meaning |
| --- | --- | --- |
| `folder` | `/News` | Where editions are kept. |
| `name` | none | Optional start of the file names to use, case ignored. Without it, every dated file in the folder counts. |
| `keep` | `7` | Editions to keep, the newest included. `0` keeps them all. |
| `plugin` | `dayfold` | Plugin whose catalog opens when today's edition isn't on the card. `""` opens the newest edition whatever its date. |

A **Today's Paper** entry appears at the top of the Home menu once the file exists. An older file with
`url`, `username` or `password` still works; those keys are ignored now.

## What a press does

1. The folder is checked for editions: EPUB, XTC, TXT or Markdown files whose name starts with `name`
   and contains a date written `YYYY-MM-DD`, such as `Dayfold _ 2026-12-21 _ Nº 5.epub`.
2. Editions beyond `keep` are deleted, oldest first by that date, with their reading cache and their
   Recent Books entry. Files without a date, other file types and partial downloads are never touched.
3. When the newest edition carries today's date, it opens. Otherwise the `plugin`'s catalog opens, such as
   **Dayfold**, so you can download today's edition; Back leads to the Plugins list, then Home. Today comes
   from the clock and the time zone in Settings. On a device without a clock, or with `"plugin": ""`, the newest
   edition opens whatever its date, and the catalog opens only when the folder is empty. The X3/X4 (ESP32-C3)
   image has no room for this shortcut: there the newest edition opens whatever its date, and the Plugins list
   opens when the folder is empty.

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
4. On the reader, open **Home > Plugins > Dayfold**, pick an edition and download it. Editions are listed by
   title, so the newest is at the bottom.
5. Go back Home and press **Today's Paper**. Next time, when today's edition isn't on the card yet, the same
   press opens the Dayfold catalog for you.

The token is saved in `/plugins/dayfold/token.json` and travels in the feed links, so anyone with the SD card
can read it.

## Check on hardware

- Serial log lines start with `[PAPER]`: `Deleted /News/...` for each old edition, and `No edition for today`
  before the plugin catalog opens.
- Plugin catalog lines start with `[PCAT]`.
