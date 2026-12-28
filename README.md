# Album Mosaic Plugin for Fooyin

Fooyin plugin providing two infinite-scrolling cover wall widgets:

- **Album Mosaic** — one square tile per album
- **Artist Mosaic** — one circular tile per artist, with optional artist artwork downloads

![Album Mosaic demo](docs/demo.gif)

## Features

### Grid & Navigation

- **Infinite Grid**: cyclic scrolling through your Fooyin collection
- **Stable Scrolling**: the item order is kept while scrolling, so already loaded covers do not jump around
- **Adaptive Grid**: square cells automatically sized to fit the screen
- **Configurable Column Count**: settings dialog or Ctrl+mouse wheel zoom
- **Configurable Background Color**
- **Sorting**: random, alphabetical, year, rating, play count or recently played where applicable
- **A-Z Jump Bar**: available in alphabetical artist/album sorting, including type-to-jump keyboard navigation

### Cover Loading

- **Shared Cover Repository**: uses Fooyin's shared `CoverRepository` for efficient cover loading
- **Adaptive Cover Size**: automatically selects the best thumbnail size for cell dimensions
- **Distinct Placeholders**: album placeholders and colored artist initials when no artwork exists
- **No-Flash Animation**: covers are checked for readiness before switching
- **Effective Artist Fallback**: tracks without an AlbumArtist tag still appear through Fooyin's artist/composer/performer fallback

### Artist Artwork

- **Automatic or On-Demand Downloads**: missing artist covers can be fetched in bulk or when visible tiles need them
- **Source Chain**: Deezer → AudioDB → Discogs
- **Negative Cache**: artists with no available artwork are not retried indefinitely
- **Safe Storage**: downloaded art is stored in the plugin cache, plus `artist.jpg` only in directories unambiguously belonging to that artist
- **Compilation Safety**: ambiguous shared compilation directories are not polluted with incorrect artist images

### Animations

- **5 Animation Types**: 3D Flip, Crossfade, Slide, Zoom, Page Curl
- **Random Mode**: randomly selects a concrete animation type for each batch
- **3 Speeds**: Fast (250ms), Medium (800ms), Slow (2000ms)
- **3 Scopes**: Single cell, Multiple cells, Wave
- **Easing**: cubic ease-in-out for smooth start/stop

### Playback & Interaction

- **Double-Click Playback**: creates a playlist and plays the album/artist through `PlaylistHandler`
- **Correct Disc/Track Ordering**: numeric-aware ordering keeps track 2 before track 10
- **Context Menu**: Play, Play Next, Replace Queue, Fooyin track actions, Show in Library, cover search, settings
- **Artist Cover Download Action**: manual retry from the Artist Mosaic context menu
- **Currently Playing Highlight**: green border on the matching tile
- **Hover Tooltip**: item name displayed on hover

### Filtering, Search & Persistence

- **Genre Filter** and **Artist Filter**, including custom typed values
- **Search Integration** through Fooyin's `searchEvent()`
- **Per-Instance Layout State**: columns, scroll offset, animation, sorting, colors and filters are saved in the layout
- **Dynamic Library Updates**: debounced reloads on library/metadata changes
- **Empty Library Handling**: the mosaic is cleared when the library becomes empty

## Prerequisites

- **Fooyin 0.12.6 or 0.16.x**
- Development headers matching the Fooyin plugin ABI of the target runtime
- CMake (>= 3.14), Ninja, Qt6 and a C++ compiler

> **Important ABI note**: one compiled plugin binary cannot serve both ABI generations.
>
> | Fooyin | Embedded plugin IID |
> |---|---|
> | 0.12.x | `org.fooyin.fooyin.plugin/1.0` |
> | 0.16.x | `org.fooyin.fooyin.plugin/2` |
>
> Fooyin refuses a mismatched plugin before loading it. Rebuild the plugin with headers matching your installed Fooyin instead of copying an old `.so`.

## Installation

### Option 1: Install via Fooyin GUI

1. Download a release asset matching your Fooyin version/ABI
2. Open Fooyin → Settings → Plugins
3. Click "Install…" and select the `.so` file
4. Restart Fooyin

If no current 0.16.x asset is available, build from source as described below. Older 0.12.x assets will not load in Fooyin 0.16.x.

### Option 2: Manual copy

```bash
cp fyplugin_albummosaicplugin.so ~/.local/lib/fooyin/plugins/fyplugin_albummosaicplugin.so
```

### Option 3: Arch Linux (AUR)

```bash
yay -S fooyin-plugin-albummosaic
```

### Option 4: Build from source

```bash
git clone https://github.com/dewiweb/fooyin-album-mosaic-plugin.git
cd fooyin-album-mosaic-plugin

# Uses FOOYIN_SDK or the development machine's default SDK prefix
./scripts/build.sh --install
```

Manual CMake equivalent:

```bash
cmake -S . -B build -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_PREFIX_PATH=/path/to/fooyin-sdk
cmake --build build
cp build/fyplugin_albummosaicplugin.so ~/.local/lib/fooyin/plugins/
```

Distro packages often do not ship Fooyin development headers. In that case, build Fooyin once from the matching source commit/tag with `-DINSTALL_HEADERS=ON` and use that prefix as `FOOYIN_SDK`/`CMAKE_PREFIX_PATH`.

### Flatpak

The Flathub Fooyin is built inside the KDE runtime. For a reproducible compatible plugin, build inside the matching SDK:

```bash
flatpak install org.kde.Sdk/x86_64/6.11
./scripts/build-flatpak.sh --install
```

A quick copy mode exists (`--copy`), but it depends on the Qt/C++ runtime inside the sandbox and is less reproducible.

## Usage

1. Open Fooyin
2. Enter layout editing mode
3. Add **Album Mosaic** and/or **Artist Mosaic** to your layout
4. Right-click the widget → **More Settings…** to configure animation, columns, sorting, background and filters
5. Use the mouse wheel to scroll; Ctrl+wheel changes the column count
6. Double-click a tile to play it
7. Right-click a tile for playback, library and artwork actions

Each widget instance keeps its own configuration in the layout, so several mosaics can run side by side with different settings.

Debug logs are opt-in:

```bash
QT_LOGGING_RULES="fy.albummosaic.debug=true" fooyin
```

## Build Scripts

| Script | Usage |
|--------|-------|
| `scripts/build.sh` | `./scripts/build.sh --install` — build for the system Fooyin and install |
| `scripts/build-flatpak.sh` | `./scripts/build-flatpak.sh --install` — build inside the KDE Flatpak SDK |
| `scripts/test.sh` | `./scripts/test.sh [--target=system\|dev\|flatpak\|old] [--skip-single]` — launch a test instance |

## Architecture

- `albummosaicplugin.h/cpp` — plugin entry point, settings registration, shared cover provider/downloader
- `mosaicwidgetbase.*` — shared grid, scrolling, animations, painting, context menu, settings and layout persistence
- `albummosaicwidget.h/cpp` — album grouping and front-cover behavior
- `artistmosaicwidget.h/cpp` — artist grouping, avatar tiles, artist-cover synchronization
- `artistcoverdownloader.h/cpp` — serialized Deezer/AudioDB/Discogs downloader
- `artistcoverpaths.h` — normalized artist identity, cache paths, negative-cache helpers
- `mosaicsettingsdialog.h/cpp` — shared settings dialog
- `mosaiclogging.h` — `fy.albummosaic` logging category

## Compatibility

| Fooyin version | Status |
|---|---|
| 0.16.x | Supported; requires a plugin binary built with IID `/2` headers |
| 0.12.6 | Legacy supported; requires a plugin binary built with IID `/1.0` headers |
| 0.10.3 and below | Not compatible |

## License

GNU General Public License v3.0

## Acknowledgments

- [Fooyin](https://github.com/fooyin/fooyin) for its plugin system and cover APIs
- [fooyin-plugin-examples](https://github.com/fooyin/fooyin-plugin-examples) for the development guidelines
