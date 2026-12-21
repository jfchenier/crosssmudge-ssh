# Today's Paper

One Home entry that opens the newest edition of a newspaper or digest, such as a
[Dayfold](https://github.com/JonathanLemes/dayfold) edition, and deletes old ones.

Today's Paper downloads nothing itself. Editions reach the card through a plugin catalog, such as the
Dayfold plugin below, or by copying files to the folder. Any service that a plugin catalog can list works
the same way.

Today's Paper is built into the X4 Classic, X4 Pro and other ESP32-S3 images. The X3/X4 (ESP32-C3) image
leaves it out because it has no room left; the Dayfold plugin works there too.

## Set it up

Create `/.crosssmudge/daily-paper.json` on the SD card:

```json
{
  "folder": "/News",
  "name": "Dayfold",
  "keep": 7
}
```

| Key | Default | Meaning |
| --- | --- | --- |
| `folder` | `/News` | Where editions are kept. |
| `name` | none | Optional start of the file names to use, case ignored. Without it, every dated file in the folder counts. |
| `keep` | `7` | Editions to keep, the newest included. `0` keeps them all. |

A **Today's Paper** entry appears at the top of the Home menu once the file exists. An older file with
`url`, `username` or `password` still works; those keys are ignored now.

## What a press does

1. The folder is checked for editions: EPUB, XTC, TXT or Markdown files whose name starts with `name`
   and contains a date written `YYYY-MM-DD`, such as `Dayfold _ 2026-12-21 _ Nº 5.epub`.
2. Editions beyond `keep` are deleted, oldest first by that date, with their reading cache and their
   Recent Books entry. Files without a date, other file types and partial downloads are never touched.
3. The newest edition opens. When the folder has none yet, the **Plugins** catalog opens instead, so you
   can download one.

If `daily-paper.json` can't be read, the newest edition in `/News` still opens, and nothing is deleted.

## Dayfold plugin

`plugins/dayfold.crosspoint-plugin/` in this repository lists the editions on your Dayfold server through
its OPDS feed (`/opds`, the last 30 editions) and downloads the one you pick to `/News`.

1. Enable **Settings > System > Plugins**.
2. Copy the contents of `plugins/dayfold.crosspoint-plugin/` to `/plugins/dayfold/` on the SD card.
3. Open **Home > File Transfer > Join a Network**, open the reader's address in a browser, and fill in the
   **Dayfold** card on the Settings page: your server address (for example `https://dayfold.example.com`),
   the feed token from Dayfold's Distribution settings, and the download folder.
4. On the reader, open **Home > Plugins > Dayfold**, pick an edition and download it. Editions are listed by
   title, so the newest is at the bottom.
5. Go back Home and press **Today's Paper**.

The token is saved in `/plugins/dayfold/token.json` and travels in the feed links, so anyone with the SD card
can read it.

## Check on hardware

- Serial log lines start with `[PAPER]`: `Opening /News/...`, `Deleted old edition ...`,
  `No edition in /News; opening Plugins`.
- Plugin catalog lines start with `[PCAT]`.
