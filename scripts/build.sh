#!/usr/bin/env bash
#
# Build the Album Mosaic plugin against a specific Fooyin installation.
#
# Usage:
#   ./scripts/build.sh                 # Build for the system fooyin (default)
#   ./scripts/build.sh --target=system # Build for /usr/bin/fooyin (0.16.2 package)
#   ./scripts/build.sh --target=deb    # Alias of --target=system
#   ./scripts/build.sh --target=dev    # Build/run against the matching dev prefix
#   ./scripts/build.sh --target=flatpak # Build inside flatpak SDK sandbox
#   ./scripts/build.sh --clean         # Remove build dir before building
#   ./scripts/build.sh --install       # Also install after build
#
# The Ubuntu/Mint fooyin package does not ship development headers. Native
# builds therefore use the matching SDK in FOOYIN_SDK, defaulting to:
#   /home/dewi/newhome/fooyin-0.16.2-dev
# That prefix is built from fooyin commit 400c61be7, the exact commit of the
# installed 0.16.2.g400c61be package.
#
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
BUILD_DIR="$PROJECT_DIR/build"

# --- Defaults ---
TARGET="system"
DO_CLEAN=false
DO_INSTALL=false
DEFAULT_SDK_PREFIX="/home/dewi/newhome/fooyin-0.16.2-dev"

# --- Parse args ---
for arg in "$@"; do
    case "$arg" in
        --target=*) TARGET="${arg#--target=}" ;;
        --clean)    DO_CLEAN=true ;;
        --install)  DO_INSTALL=true ;;
        --help|-h)
            grep '^#' "$0" | sed 's/^# \?//'
            exit 0
            ;;
        *)
            echo "Unknown argument: $arg" >&2
            exit 1
            ;;
    esac
done

# --- Target configuration ---
case "$TARGET" in
    system|deb)
        # /usr/bin/fooyin 0.16.2.g400c61be. The package has no headers, so use
        # the exact-commit SDK prefix and patch the installed plugin back to
        # the package runtime library directory.
        FOOYIN_SDK_PREFIX="${FOOYIN_SDK:-$DEFAULT_SDK_PREFIX}"
        FOOYIN_CMAKE_DIR="$FOOYIN_SDK_PREFIX/lib/cmake/fooyin"
        RUNTIME_LIBRARY_DIR="/usr/lib/fooyin"
        TARGET_DESCRIPTION="system package (/usr/bin/fooyin)"
        PLUGIN_INSTALL_DIR="$HOME/.local/lib/fooyin/plugins"
        ;;
    dev)
        # Matching Fooyin build installed in a user-owned prefix.
        FOOYIN_SDK_PREFIX="${FOOYIN_SDK:-$DEFAULT_SDK_PREFIX}"
        FOOYIN_CMAKE_DIR="$FOOYIN_SDK_PREFIX/lib/cmake/fooyin"
        RUNTIME_LIBRARY_DIR="$FOOYIN_SDK_PREFIX/lib/fooyin"
        TARGET_DESCRIPTION="dev prefix ($FOOYIN_SDK_PREFIX)"
        PLUGIN_INSTALL_DIR="$HOME/.local/lib/fooyin/plugins"
        ;;
    flatpak)
        # Flatpak build — handled by build-flatpak.sh. Remove only the
        # build.sh-specific target argument and pass real flatpak options through.
        flatpak_args=()
        for arg in "$@"; do
            case "$arg" in
                --target=*) ;;
                *) flatpak_args+=("$arg") ;;
            esac
        done
        exec "$SCRIPT_DIR/build-flatpak.sh" "${flatpak_args[@]}"
        ;;
    *)
        echo "Unknown target: $TARGET (use: system, deb, dev, flatpak)" >&2
        exit 1
        ;;
esac

echo "=== Album Mosaic Plugin Build ==="
echo "  Target:        $TARGET_DESCRIPTION"
echo "  SDK prefix:    $FOOYIN_SDK_PREFIX"
echo "  CMake dir:     $FOOYIN_CMAKE_DIR"
echo "  Runtime libs:  $RUNTIME_LIBRARY_DIR"
echo "  Install dir:   $PLUGIN_INSTALL_DIR"
echo ""

if [ ! -f "$FOOYIN_CMAKE_DIR/FooyinConfig.cmake" ]; then
    echo "ERROR: Fooyin CMake config not found at $FOOYIN_CMAKE_DIR/FooyinConfig.cmake" >&2
    echo "       Build the matching Fooyin SDK with INSTALL_HEADERS=ON first," >&2
    echo "       or point FOOYIN_SDK at an existing SDK prefix." >&2
    exit 1
fi

# --- Clean ---
if $DO_CLEAN && [ -d "$BUILD_DIR" ]; then
    echo "=== Cleaning build dir ==="
    rm -rf "$BUILD_DIR"
fi

# --- Configure ---
echo "=== Configuring (CMake) ==="
cmake -S "$PROJECT_DIR" -B "$BUILD_DIR" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DFooyin_DIR="$FOOYIN_CMAKE_DIR"

# --- Build ---
echo "=== Building ==="
cmake --build "$BUILD_DIR" --parallel "$(nproc)"

echo ""
echo "=== Build complete ==="
echo "  Plugin: $BUILD_DIR/fyplugin_albummosaicplugin.so"

# --- Install ---
if $DO_INSTALL; then
    echo ""
    echo "=== Installing to $PLUGIN_INSTALL_DIR ==="
    mkdir -p "$PLUGIN_INSTALL_DIR"

    # Copy the .so (not symlink — flatpak can't follow symlinks to /home/dewi/newhome)
    cp "$BUILD_DIR/fyplugin_albummosaicplugin.so" \
       "$PLUGIN_INSTALL_DIR/fyplugin_albummosaicplugin.so"
    chmod 755 "$PLUGIN_INSTALL_DIR/fyplugin_albummosaicplugin.so"

    echo "  Installed (copy): $PLUGIN_INSTALL_DIR/fyplugin_albummosaicplugin.so"
    echo "  -> $BUILD_DIR/fyplugin_albummosaicplugin.so"

    # Resolve libfooyin_* from the runtime being targeted, not necessarily
    # from the SDK prefix used at compile time.
    if command -v patchelf >/dev/null 2>&1; then
        patchelf --set-rpath "$RUNTIME_LIBRARY_DIR" \
                 "$PLUGIN_INSTALL_DIR/fyplugin_albummosaicplugin.so"
        echo "  RUNPATH: $RUNTIME_LIBRARY_DIR"
    else
        echo "  WARNING: patchelf not found; RUNPATH was not adjusted" >&2
    fi
fi
