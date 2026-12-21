# Today's Paper

One Home entry that fetches a daily EPUB, such as a [Dayfold](https://github.com/JonathanLemes/dayfold)
edition, opens it, and deletes old editions.

## Set it up

Create `/.crosssmudge/daily-paper.json` on the SD card:

```json
{
  "url": "https://dayfold.example.com/feed/latest.epub?token=YOUR_TOKEN",
  "name": "Dayfold",
  "folder": "/News",
  "keep": 7
}
```

| Key | Default | Meaning |
| --- | --- | --- |
| `url` | (required) | Link to the newest edition. For Dayfold, the token-protected `/feed/latest.epub` link. |
| `name` | `Daily` | Start of each file name: `<name> YYYY-MM-DD.epub`. |
| `folder` | `/News` | Where editions are saved. Created if missing. |
| `keep` | `7` | Editions to keep, today's included. `0` keeps them all. |
| `username`, `password` | none | Optional HTTP Basic auth, sent only to the `url`'s host. |

The file is plain text, so anyone with the SD card can read the token. A **Today's Paper** entry
appears at the top of the Home menu once the file exists.

## What a press does

1. If today's file (`/News/Dayfold 2026-12-21.epub`) is already on the card, it opens straight away
   without Wi-Fi.
2. Otherwise the device restarts into a small network mode (like the OPDS browser), joins your saved
   Wi-Fi, and downloads the link to `<name> YYYY-MM-DD.epub.part`. On success, the file is renamed
   and opened. A failed or cancelled download leaves no file behind.
3. Older editions beyond `keep` are deleted, with their reading cache and their Recent Books entry.
   Only files named exactly `<name> YYYY-MM-DD.epub` are deleted, so other books in the folder are
   safe.

"Today" is the local date: the RTC plus the time zone in Settings, or NTP when the device has no
RTC. An edition fetched before your server publishes the new one is saved under today's date, and is
not fetched again that day. Delete the file to fetch again.

## Check on hardware

- Serial log lines start with `[PAPER]`: `Downloading today's edition to ...`,
  `Today's edition already on SD`, `Deleted old edition ...`.
- A missing or broken config shows an error asking you to check the file.
