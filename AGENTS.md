# Album Mosaic Plugin — Development Guide

## Project Overview

Fooyin plugin registering two cover-mosaic widgets (album + artist) with infinite scrolling, 3D flip animations, genre/artist filtering, and click-to-play.

- **Repository**: https://github.com/dewiweb/fooyin-album-mosaic-plugin
- **Language**: C++ (Qt6)
- **Build system**: CMake + Ninja
- **License**: GPL-3.0

## Fooyin Plugin ABI

The same source supports both current plugin ABI generations, but one compiled
binary only supports the IID it was built against:

| Fooyin version | Plugin IID | Status |
|----------------|------------|--------|
| 0.12.6 | `org.fooyin.fooyin.plugin/1.0` | legacy supported target |
| 0.16.x | `org.fooyin.fooyin.plugin/2` | current target |

Always build with headers from the same plugin-ABI generation as the intended
runtime. A `/1.0` binary is rejected by Fooyin 0.16.x before it is even loaded;
a `/2` binary is likewise incompatible with 0.12.x.

## Fooyin Installations on This System

| Target | Binary | Version | Headers/SDK | Plugin dir |
|--------|--------|---------|-------------|------------|
| `system`/`deb` | `/usr/bin/fooyin` | 0.16.2.g400c61be (distro package) | package ships no headers; use `/home/dewi/newhome/fooyin-0.16.2-dev` | `~/.local/lib/fooyin/plugins/` |
| `dev` | `/home/dewi/newhome/fooyin-0.16.2-dev/bin/fooyin` | 0.16.2 exact-commit build | `/home/dewi/newhome/fooyin-0.16.2-dev` | `~/.local/lib/fooyin/plugins/` |
| `flatpak` | `flatpak run org.fooyin.fooyin` | 0.16.2 (flathub, KDE/Qt 6.11 runtime) | inside sandbox | `~/.local/lib/fooyin/plugins/` (override already set) |
| `old` | `/usr/local/bin/fooyin` | 0.16.2 custom binary | `/usr/local/include/fooyin` is stale 0.10.3 — do **not** use these headers | `~/.local/lib/fooyin/plugins/` |
| legacy | `/home/dewi/newhome/fooyin-dev/bin/fooyin` | 0.12.6 source build | `/home/dewi/newhome/fooyin-dev` | broken on Mint 27 (`libtag.so.1`/FFmpeg 60 missing); useful only as a legacy compile target |

Important PATH trap: `~/.local/bin/fooyin` is currently a symlink to the broken
legacy `/home/dewi/newhome/fooyin-dev/bin/fooyin`. It shadows `/usr/bin/fooyin`
when typing plain `fooyin`. Use `/usr/bin/fooyin` explicitly unless/until that
symlink is removed or repointed.

## Build Workflow

### Prerequisites

The distro package does not ship development headers. The exact-commit SDK for
`/usr/bin/fooyin` is already installed at `/home/dewi/newhome/fooyin-0.16.2-dev`.
To recreate it:

```bash
cd /home/dewi/newhome/Github/fooyin
git worktree add ../fooyin-400c61be 400c61be71eb1d80a7e4347bf954df38b568b679
cd ../fooyin-400c61be
cmake -S . -B build -G Ninja \
    -DCMAKE_INSTALL_PREFIX=/home/dewi/newhome/fooyin-0.16.2-dev \
    -DCMAKE_BUILD_TYPE=Release \
    -DINSTALL_HEADERS=ON
cmake --build build --parallel "$(nproc)"
cmake --install build
```

`FOOYIN_SDK` can point scripts at another SDK prefix when needed.

### Build the Plugin

```bash
# Build for /usr/bin/fooyin using the exact-commit SDK — default
./scripts/build.sh --install

# Clean rebuild
./scripts/build.sh --clean --install

# Build against/run with the user-prefix dev installation
./scripts/build.sh --target=dev --install

# Build for flatpak inside org.kde.Sdk/6.11 (proper reproducible mode)
./scripts/build-flatpak.sh --install

# Quick flatpak copy using the native build (less reproducible)
./scripts/build-flatpak.sh --install --copy
```

The native `--install` flag **copies** the `.so` to `~/.local/lib/fooyin/plugins/`
and patches its RUNPATH for the selected runtime. A copy (not symlink) is used
because the flatpak sandbox cannot follow symlinks into `/home/dewi/newhome/`.

**Flatpak note**: the flathub fooyin is also 0.16.2 and uses IID `/2`, but it
runs Qt 6.11 while the system currently has Qt 6.10.2. The proper build should
run inside `org.kde.Sdk/x86_64/6.11`; that SDK is not currently installed. The
`--copy` mode can work because Qt 6 is backward-compatible within a major
version, but it depends on the C++/Qt runtime contents of the sandbox and is
not as reproducible.

### Test the Plugin

```bash
# Launch system fooyin (/usr/bin, 0.16.2) — default
./scripts/test.sh

# Launch as an independent instance even if fooyin is already running
./scripts/test.sh --skip-single

# Launch dev-prefix fooyin
./scripts/test.sh --target=dev

# Launch flatpak fooyin
./scripts/test.sh --target=flatpak

# Launch custom /usr/local fooyin
./scripts/test.sh --target=old

# Run under gdb for debugging
./scripts/test.sh --debug

# Show fooyin + plugin debug logs (fy.albummosaic)
./scripts/test.sh --logs
```

## Architecture

### File Structure

- `albummosaicplugin.h/cpp` — Plugin entry point (registers both widgets, creates CoverProvider, owns shared ArtistCoverDownloader)
- `mosaicwidgetbase.h/cpp` — Shared mosaic infrastructure (infinite scroll, context menu, settings). Mode-specific behaviour goes through pure virtual hooks (`loadItems`, `coverType`, `itemKeyForParts`, `fetchCover`, `onCoverAdded`, `tracksForItem`, `drawPlaceholder`, `availableSortModes`, `tileRadius`, `settingsPrefix`, ...)
- `mosaicwidgetbase_anim.cpp` — Same class, split unit: cover-swap animation system (batch building, candidate sampling, Flip3D/Crossfade/Slide/Zoom/PageCurl triggers)
- `mosaicwidgetbase_paint.cpp` — Same class, split unit: `paintEvent`, resize debounce, scaled-cover cache, visible-key tracking, fade-in
- `albummosaicwidget.h/cpp` — Album mosaic: one square tile per album (`album|effectiveAlbumArtist` key, `Track::Cover::Front`)
- `artistmosaicwidget.h/cpp` — Artist mosaic: one circular avatar tile per artist (`effectiveAlbumArtist` key, `Track::Cover::Artist`, cover sync + downloader)
- `artistcoverpaths.h` — Inline helpers for the md5-keyed artist-cover store (`cachePathFor`, `failedPathFor`, `markFailed`, `normArtistDirName`, `parentPathFor`) shared by widget + downloader
- `mosaicsettingsdialog.h/cpp` — Shared settings dialog parameterized by settings prefix + artist flag
- `artistcoverdownloader.h/cpp` — Artist cover downloader (shared singleton, source chain Deezer → AudioDB → Discogs)
- `mosaiclogging.h` — Shared Qt logging category (`fy.albummosaic`); debug logs are opt-in
- `metadata.json` — Plugin metadata for Fooyin
- `CMakeLists.txt` — Build configuration
- `scripts/` — Build and test automation scripts

### Two Widgets, One Plugin

The plugin registers **two independent widgets** in the layout editor:

- **`AlbumMosaic`** — groups tracks by album, square front covers, "Play Album"
- **`ArtistMosaic`** — groups tracks by effective album artist, circular avatar tiles, "Play Artist" (all artist tracks sorted by album/disc/track number)

`effectiveAlbumArtist(true)` is used rather than raw `albumArtist()`: tracks
without an AlbumArtist tag still appear through Fooyin's Artist/composer/performer
fallback, and compilation-tagged albums can group as "Various Artists" instead
of disappearing. The pseudo-artist "Various Artists" is never auto-downloaded.

Each widget has its own settings namespace (`AlbumMosaic/*` vs `ArtistMosaic/*`) so sort/columns/filters stay independent. The former `DisplayMode` toggle was removed when the single widget split into two subclasses — layouts saved with `displayMode=Artist` reload as album mosaics; add an `ArtistMosaic` widget instead.

Artist covers are resolved through a source chain **Deezer → AudioDB → Discogs** (fast single-request, no-auth sources first; throttled 3-request Discogs only as last resort — Lollypop pattern). Downloads are triggered two ways: a bulk `downloadMissing` pass and **on-demand** `enqueueArtist` calls when a visible tile has no cover (priority front-insert, deduped). Artists that fail on every source get a `<md5>.none` **negative-cache marker** so they are never re-queued — and a successful save clears it.

Covers are saved to:

| Location | Purpose | Found by |
|----------|---------|----------|
| `~/.local/share/fooyin/artistcovers/<md5(artist)>.jpg` | Plugin cache | Plugin fallback (always works) |
| `<track_dir>/artist.jpg` | Fooyin native | `%path%/artist.*` (default config) — only when the dir holds a single artist |
| `<artist_parent_dir>/artist.jpg` | Other players | Convention (MusicBee, MediaMonkey) — only when the parent dir is named after the artist |

Directories shared by several artists (compilations) are detected from ALL library tracks: `artist.jpg` there is ambiguous, so `PreferEmbedded` is used and the downloader never writes to such dirs. A parent directory is never used for artist art unless its own directory name matches the artist identity; otherwise a generic parent such as `/Music/Compilations/artist.jpg` would leak one image to unrelated artists.

The downloader is a **shared singleton** owned by `AlbumMosaicPlugin` — multiple widget instances share one queue, preventing duplicate downloads. Downloaded bytes are decoded as images before caching; non-JPEG formats are converted so the `.jpg` cache filename remains accurate.

### Plugin Settings

Global defaults in `AlbumMosaic/*` and `ArtistMosaic/*`; per-widget config is serialized in the layout via `saveLayoutData`/`loadLayoutData` and wins over these defaults. `loadLayoutData` reapplies filters, sort order, columns and scroll state rather than only deserializing them.

- `<prefix>/EnableAnim` (bool) — Enable/disable cover-swap animation
- `<prefix>/AnimType` (string) — `Flip3D` (default), `Crossfade`, `Slide`, `Zoom`, `PageCurl`, `Random`
- `<prefix>/AnimSpeed` (string) — `Fast`, `Medium` (default), `Slow`
- `<prefix>/AnimScope` (string) — `Single` (default), `Multiple`, `Wave`
- `<prefix>/ColumnCount` (int) — Number of columns in the grid (1–30)
- `<prefix>/SortMode` (string) — `Random` (default), `Alphabetical`, `Year`, `YearDesc`, `Rating`, `PlayCount`, `Recent` (artist widget: no Year/Rating)
- `<prefix>/BgColor` (string) — Background color (hex)
- `<prefix>/GenreFilter` (string) — Filter by genre
- `<prefix>/ArtistFilter` (string) — Filter by artist
- `ArtistMosaic/AutoDownloadArtistCovers` (bool) — Auto-download missing artist covers on startup

### Key APIs Used

- `Fooyin::MusicLibrary` — Album/artist metadata loading and change signals
- `Fooyin::CoverProvider` — Cover loading (external files, embedded, parent directory)
- `Fooyin::CoverRepository` — Cache invalidation after cover downloads
- `Fooyin::NetworkAccessManager` — HTTP requests to Deezer/AudioDB/Discogs
- `Fooyin::SettingsManager` — Plugin settings
- `Fooyin::FyWidget` — Base widget class
- `Fooyin::PlayerController` — Playback control

## Disk Space Notes

- `/` (sda3): **14G free** — system only, still tight; do NOT build here
- `/home/dewi/newhome` (sdb1): **206G free** — all dev work goes here
- `/home/dewi/extended` (sdc1): **125G free** — music storage

## Common Tasks

### After modifying plugin source

```bash
./scripts/build.sh --install && ./scripts/test.sh --skip-single
```

### After updating the exact-commit SDK

```bash
cd /home/dewi/newhome/Github/fooyin-400c61be
cmake --build build --parallel "$(nproc)"
cmake --install build
```

### Verify plugin loads

```bash
./scripts/test.sh --logs --skip-single 2>&1 | grep -i 'mosaic\|plugin'
```

### Verify which plugin IID was embedded

```bash
strings build/fyplugin_albummosaicplugin.so | grep 'org\.fooyin\.fooyin\.plugin/'
# Expected for Fooyin 0.16.x: org.fooyin.fooyin.plugin/2
```
