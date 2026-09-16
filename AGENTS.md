# Album Mosaic Plugin — Development Guide

## Project Overview

Fooyin plugin registering two cover-mosaic widgets (album + artist) with infinite scrolling, 3D flip animations, genre/artist filtering, and click-to-play.

- **Repository**: https://github.com/dewiweb/fooyin-album-mosaic-plugin
- **Language**: C++ (Qt6)
- **Build system**: CMake + Ninja
- **License**: GPL-3.0

## Fooyin Installations on This System

| Target | Binary | Version | Headers | Plugin dir |
|--------|--------|---------|---------|------------|
| `dev` | `fooyin` (symlink in `~/.local/bin`) | 0.12.6 (from source) | `/home/dewi/newhome/fooyin-dev/include/fooyin/` | `~/.local/lib/fooyin/plugins/` |
| `deb` | `/usr/bin/fooyin` | 0.12.6 (deb package) | uses dev headers | `~/.local/lib/fooyin/plugins/` |
| `flatpak` | `flatpak run org.fooyin.fooyin` | 0.12.6 (flathub, Qt 6.11.1) | inside sandbox | `~/.local/lib/fooyin/plugins/` (needs override) |
| `old` | `/usr/local/bin/fooyin` | 0.10.3 (from source, backup) | `/usr/local/include/fooyin/` | `~/.local/lib/fooyin/plugins/` |

The `dev` target is the default — `fooyin` in PATH now points to `/home/dewi/newhome/fooyin-dev/bin/fooyin` via a symlink in `~/.local/bin/`. The old 0.10.3 in `/usr/local/bin/fooyin` is still present but shadowed by the symlink.

## Build Workflow

### Prerequisites

Fooyin 0.12.6 must be built from source with headers (one-time setup):

```bash
cd /home/dewi/newhome/Github/fooyin
git checkout build-0.12.6   # branch on tag v0.12.6
cmake -S . -B build -G Ninja \
    -DCMAKE_INSTALL_PREFIX=/home/dewi/newhome/fooyin-dev \
    -DCMAKE_BUILD_TYPE=Release \
    -DINSTALL_HEADERS=ON
cmake --build build --parallel $(nproc)
cmake --install build
```

### Build the Plugin

```bash
# Build against dev fooyin (0.12.6 from source) — default
./scripts/build.sh --install

# Clean rebuild
./scripts/build.sh --clean --install

# Build for flatpak (requires org.kde.Sdk/6.11, or use --copy for quick install)
./scripts/build-flatpak.sh --install
./scripts/build-flatpak.sh --install --copy  # quick copy + patchelf (may fail: Qt 6.4→6.11)
```

The `--install` flag **copies** the `.so` to `~/.local/lib/fooyin/plugins/` and patches the RUNPATH to include both native and flatpak library paths. A copy (not symlink) is used because the flatpak sandbox can't follow symlinks to `/home/dewi/newhome/`.

**Flatpak note**: The flatpak fooyin uses Qt 6.11.1 while the system has Qt 6.4.2. A plugin built with Qt 6.4.2 may not load in the flatpak due to ABI incompatibility. For a proper flatpak build, install `org.kde.Sdk/x86_64/6.11` and run `./scripts/build-flatpak.sh --install` (builds inside the SDK sandbox). The `--copy` mode copies the dev build and patches the RUNPATH, but may fail to load. The flatpak also needs a filesystem override (handled automatically by the script):
```bash
flatpak override --user org.fooyin.fooyin --filesystem=~/.local/lib/fooyin
```

### Test the Plugin

```bash
# Launch dev fooyin (0.12.6 from source) — default
./scripts/test.sh

# Launch deb fooyin
./scripts/test.sh --target=deb

# Launch flatpak fooyin
./scripts/test.sh --target=flatpak

# Launch old fooyin 0.10.3
./scripts/test.sh --target=old

# Run under gdb for debugging
./scripts/test.sh --debug

# Show debug logs
./scripts/test.sh --logs
```

## Architecture

### File Structure

- `albummosaicplugin.h/cpp` — Plugin entry point (registers both widgets, creates CoverProvider, owns shared ArtistCoverDownloader)
- `mosaicwidgetbase.h/cpp` — Shared mosaic infrastructure (infinite scroll, context menu, settings). Mode-specific behaviour goes through pure virtual hooks (`loadItems`, `coverType`, `itemKeyForParts`, `fetchCover`, `onCoverAdded`, `tracksForItem`, `drawPlaceholder`, `availableSortModes`, `circularTiles`, `settingsPrefix`, ...)
- `mosaicwidgetbase_anim.cpp` — Same class, split unit: cover-swap animation system (batch building, candidate sampling, Flip3D/Crossfade/Slide/Zoom/PageCurl triggers)
- `mosaicwidgetbase_paint.cpp` — Same class, split unit: `paintEvent`, resize debounce, scaled-cover cache, visible-key tracking, fade-in
- `albummosaicwidget.h/cpp` — Album mosaic: one square tile per album (`album|albumArtist` key, `Track::Cover::Front`)
- `artistmosaicwidget.h/cpp` — Artist mosaic: one circular avatar tile per artist (`albumArtist` key, `Track::Cover::Artist`, cover sync + downloader)
- `artistcoverpaths.h` — Inline helpers for the md5-keyed artist-cover store (`cachePathFor`, `failedPathFor`, `markFailed`, `normArtistDirName`) shared by widget + downloader
- `mosaicsettingsdialog.h/cpp` — Shared settings dialog parameterized by settings prefix + artist flag
- `artistcoverdownloader.h/cpp` — Artist cover downloader (shared singleton, source chain Deezer → AudioDB → Discogs)
- `metadata.json` — Plugin metadata for Fooyin
- `CMakeLists.txt` — Build configuration
- `scripts/` — Build and test automation scripts

### Two Widgets, One Plugin

The plugin registers **two independent widgets** in the layout editor:

- **`AlbumMosaic`** — groups tracks by album, square front covers, "Play Album"
- **`ArtistMosaic`** — groups tracks by `albumArtist`, circular avatar tiles, "Play Artist" (all artist tracks sorted by album/track number)

Each widget has its own settings namespace (`AlbumMosaic/*` vs `ArtistMosaic/*`) so sort/columns/filters stay independent. The former `DisplayMode` toggle was removed when the single widget split into two subclasses — layouts saved with `displayMode=Artist` reload as album mosaics; add an `ArtistMosaic` widget instead.

Artist covers are resolved through a source chain **Deezer → AudioDB → Discogs** (fast single-request, no-auth sources first; throttled 3-request Discogs only as last resort — Lollypop pattern). Downloads are triggered two ways: a bulk `downloadMissing` pass and **on-demand** `enqueueArtist` calls when a visible tile has no cover (priority front-insert, deduped). Artists that fail on every source get a `<md5>.none` **negative-cache marker** so they are never re-queued — and a successful save clears it.

Covers are saved to:

| Location | Purpose | Found by |
|----------|---------|----------|
| `~/.local/share/fooyin/artistcovers/<md5(artist)>.jpg` | Plugin cache | Plugin fallback (always works) |
| `<track_dir>/artist.jpg` | Fooyin native | `%path%/artist.*` (default config) — only when the dir holds a single artist |
| `<artist_parent_dir>/artist.jpg` | Other players | Convention (MusicBee, MediaMonkey) — only when the parent dir is named after the artist |

Directories shared by several artists (compilations) are detected from ALL library tracks: `artist.jpg` there is ambiguous, so `PreferEmbedded` is used and the downloader never writes to such dirs.

The downloader is a **shared singleton** owned by `AlbumMosaicPlugin` — multiple widget instances share one queue, preventing duplicate downloads.

### Plugin Settings

Global defaults in `AlbumMosaic/*` and `ArtistMosaic/*`; per-widget config is serialized in the layout via `saveLayoutData`/`loadLayoutData` and wins over these defaults.

- `<prefix>/EnableAnim` (bool) — Enable/disable cover-swap animation
- `<prefix>/AnimType` (string) — `Flip3D` (default), `Crossfade`, `Slide`, `Zoom`, `PageCurl`, `Random`
- `<prefix>/AnimSpeed` (string) — `Fast`, `Medium` (default), `Slow`
- `<prefix>/AnimScope` (string) — `Single` (default), `Multiple`, `Wave`
- `<prefix>/ColumnCount` (int) — Number of columns in the grid
- `<prefix>/SortMode` (string) — `Random` (default), `Alphabetical`, `Year`, `YearDesc`, `Rating`, `PlayCount`, `Recent` (artist widget: no Year/Rating)
- `<prefix>/BgColor` (string) — Background color (hex)
- `<prefix>/GenreFilter` (string) — Filter by genre
- `<prefix>/ArtistFilter` (string) — Filter by artist
- `ArtistMosaic/AutoDownloadArtistCovers` (bool) — Auto-download missing artist covers on startup

### Key APIs Used

- `Fooyin::MusicLibrary` — Album/artist metadata loading
- `Fooyin::CoverProvider` — Cover loading (external files, embedded, parent directory)
- `Fooyin::CoverRepository` — Cache invalidation after cover downloads
- `Fooyin::NetworkAccessManager` — HTTP requests to Discogs API
- `Fooyin::SettingsManager` — Plugin settings
- `Fooyin::FyWidget` — Base widget class
- `Fooyin::PlayerController` — Playback control

## Disk Space Notes

- `/` (sda3): **12G free** — system only, do NOT build here
- `/home/dewi/newhome` (sdb1): **184G free** — all dev work goes here
- `/home/dewi/extended` (sdc1): **27G free** — nearly full, avoid

## Common Tasks

### After modifying plugin source

```bash
./scripts/build.sh --install && ./scripts/test.sh
```

### After updating Fooyin source

```bash
cd /home/dewi/newhome/Github/fooyin
git pull
cmake --build build --parallel $(nproc)
cmake --install build
```

### Verify plugin loads

```bash
./scripts/test.sh --logs 2>&1 | grep -i 'mosaic\|plugin'
```
