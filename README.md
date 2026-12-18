# Pretz

A lightweight bulk music tag editor for Windows, built to work with [yt-dlp](https://github.com/yt-dlp/yt-dlp). Native Win32 and WIC in C++, with no frameworks and no third-party libraries: one small exe that starts instantly.

## Features

- **Bulk tag editing**: open a folder, select any number of tracks and edit title, artist, album, album artist, year, track, disc and comment for all of them at once. Nothing is written until you save, and only the fields you changed are touched.
- **Formats**: MP3 (ID3v2.3 / v2.4), FLAC, Ogg Vorbis / Opus and M4A/MP4.
- **Album art**: load, paste or drop an image, square-crop it, or remove it.
- **yt-dlp fix**: fills tags from yt-dlp's `.info.json` and cleans up titles ("Official Video", " - Topic", VEVO...).
- **Downloads**: paste YouTube / YouTube Music links (one per line, playlists and artist pages too), pick mp3/m4a/opus/flac and download. Songs are tagged, given album art from YouTube Music, and renamed `Title - Artist`. yt-dlp and FFmpeg are fetched for you on first use (after asking).
- **Name → tags / Rename files** with `%field%` patterns, auto-numbering in list order.
- A dark UI and per-monitor DPI scaling.

## Requirements

Windows 10 or 11 (64-bit).

## Download

Grab `pretz.exe` from the [Releases](../../releases) page. It's portable: no installer, just run it.

## Building

Install [LLVM-MinGW](https://github.com/mstorsjo/llvm-mingw):

```powershell
winget install MartinStorsjo.LLVM-MinGW.UCRT
```

Then build:

```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1        # -> build/pretzel.exe
powershell -ExecutionPolicy Bypass -File .\build.ps1 -test  # build and run the self-checks
```

## Data

Settings are stored in `%APPDATA%\Pretzel\settings.txt` (plain UTF-8 text); downloaded tools in `%LOCALAPPDATA%\Pretzel\tools`.

## Privacy

Pretz goes online only when you ask it to: downloading links (yt-dlp, plus YouTube Music for album art and artist pages), fetching yt-dlp / FFmpeg from their GitHub releases, and **Settings → Check for updates**, which asks github.com for the latest release and, if there is a newer one, downloads its `pretz.exe`.

## License

[MIT](LICENSE)

---

> **Made entirely with [Claude](https://claude.ai).** Every line of code, the build script and this README were written by Claude through [Claude Code](https://claude.com/claude-code), directed by [koltet](https://github.com/koltet).
