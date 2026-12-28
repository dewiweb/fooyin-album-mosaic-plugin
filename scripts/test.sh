#!/usr/bin/env bash
#
# Launch Fooyin for testing the Album Mosaic plugin.
#
# Usage:
#   ./scripts/test.sh              # Launch system fooyin (/usr/bin, default)
#   ./scripts/test.sh --target=system # Launch system fooyin 0.16.2 (/usr/bin)
#   ./scripts/test.sh --target=deb # Alias of --target=system
#   ./scripts/test.sh --target=dev # Launch matching dev-prefix fooyin
#   ./scripts/test.sh --target=flatpak # Launch flatpak fooyin
#   ./scripts/test.sh --target=old  # Launch custom fooyin (/usr/local/bin)
#   ./scripts/test.sh --skip-single # Do not join an already-running instance
#   ./scripts/test.sh --debug      # Run under gdb
#   ./scripts/test.sh --logs       # Show fooyin debug output (QT_LOGGING)
#   ./scripts/test.sh --timeout=30 # Kill fooyin after 30s (default: 0 = no timeout)
#   ./scripts/test.sh --monitor    # Print RSS/CPU every 5s until fooyin exits
#
set -euo pipefail

TARGET="system"
DEBUG=false
SHOW_LOGS=false
TIMEOUT=0
MONITOR=false
SKIP_SINGLE=false

for arg in "$@"; do
    case "$arg" in
        --target=*)  TARGET="${arg#--target=}" ;;
        --debug)     DEBUG=true ;;
        --logs)      SHOW_LOGS=true ;;
        --timeout=*) TIMEOUT="${arg#--timeout=}" ;;
        --monitor)   MONITOR=true ;;
        --skip-single) SKIP_SINGLE=true ;;
        --help|-h)
            grep '^#' "$0" | sed 's/^# \?//'
            exit 0
            ;;
    esac
done

# --- Determine fooyin binary and env ---
case "$TARGET" in
    system|deb)
        # System package (0.16.2.g400c61be on Mint 27/Ubuntu 26.04)
        FOOYIN_BIN="/usr/bin/fooyin"
        ;;
    dev)
        # Matching user-prefix build with SDK headers
        FOOYIN_BIN="/home/dewi/newhome/fooyin-0.16.2-dev/bin/fooyin"
        export LD_LIBRARY_PATH="/home/dewi/newhome/fooyin-0.16.2-dev/lib/fooyin:${LD_LIBRARY_PATH:-}"
        ;;
    flatpak)
        FOOYIN_BIN="flatpak"
        FLATPAK_ARGS="run org.fooyin.fooyin"
        ;;
    old)
        FOOYIN_BIN="/usr/local/bin/fooyin"
        ;;
    *)
        echo "Unknown target: $TARGET (use: system, deb, dev, flatpak, old)" >&2
        exit 1
        ;;
esac

EXTRA_ARGS=()
if $SKIP_SINGLE; then
    EXTRA_ARGS+=(--skip-single)
fi

# --- Verify binary exists ---
if [ "$TARGET" = "flatpak" ]; then
    if ! flatpak info org.fooyin.fooyin >/dev/null 2>&1; then
        echo "ERROR: Flatpak fooyin not installed." >&2
        exit 1
    fi
elif [ ! -x "$FOOYIN_BIN" ]; then
    echo "ERROR: Fooyin binary not found at $FOOYIN_BIN" >&2
    exit 1
fi

# --- Logging ---
if $SHOW_LOGS; then
    export QT_LOGGING_RULES="fooyin.debug=true;fy.albummosaic.debug=true"
    export FOOYIN_LOG_LEVEL="debug"
fi

echo "=== Launching Fooyin ($TARGET) ==="
if [ "$TARGET" = "flatpak" ]; then
    echo "  Binary: flatpak run org.fooyin.fooyin"
else
    echo "  Binary: $FOOYIN_BIN"
fi
echo "  Plugin: ~/.local/lib/fooyin/plugins/fyplugin_albummosaicplugin.so"
echo ""

# --- Launch ---
if $DEBUG; then
    if [ "$TARGET" = "flatpak" ]; then
        flatpak run --devel --command=gdb org.fooyin.fooyin \
            --args /app/bin/fooyin
    else
        gdb "$FOOYIN_BIN"
    fi
else
    if [ "$TARGET" = "flatpak" ]; then
        if [ "$TIMEOUT" -gt 0 ] || $MONITOR; then
            flatpak run org.fooyin.fooyin "${EXTRA_ARGS[@]}" &
            FOY_PID=$!
        else
            exec flatpak run org.fooyin.fooyin "${EXTRA_ARGS[@]}"
        fi
    else
        if [ "$TIMEOUT" -gt 0 ] || $MONITOR; then
            "$FOOYIN_BIN" "${EXTRA_ARGS[@]}" &
            FOY_PID=$!
        else
            exec "$FOOYIN_BIN" "${EXTRA_ARGS[@]}"
        fi
    fi
fi

# --- Timeout / monitor mode ---
if [ "$TIMEOUT" -gt 0 ] || $MONITOR; then
    # Cleanup function — always kills fooyin on exit
    cleanup() {
        if [ -n "${FOY_PID:-}" ]; then
            kill "$FOY_PID" 2>/dev/null || true
            sleep 1
            kill -9 "$FOY_PID" 2>/dev/null || true
        fi
        # Kill any leftover fooyin processes
        pkill -9 -f "$FOOYIN_BIN" 2>/dev/null || true
        if [ "$TARGET" = "flatpak" ]; then
            pkill -9 -f "flatpak run org.fooyin.fooyin" 2>/dev/null || true
        fi
    }
    trap cleanup EXIT INT TERM

    echo "  Timeout: ${TIMEOUT}s (0 = no timeout)"
    echo "  Monitor: $MONITOR"
    echo ""

    ELAPSED=0
    INTERVAL=5
    PREV_JIFFIES=""
    CLK_TCK=$(getconf CLK_TCK 2>/dev/null || echo 100)
    while kill -0 "$FOY_PID" 2>/dev/null; do
        sleep "$INTERVAL"
        ELAPSED=$((ELAPSED + INTERVAL))

        if $MONITOR; then
            RSS=$(ps -o rss= -p "$FOY_PID" 2>/dev/null | tr -d ' ' || echo "?")
            # Instantaneous CPU%: delta of utime+stime jiffies over the interval
            JIFFIES=$(awk '{print $14+$15}' /proc/"$FOY_PID"/stat 2>/dev/null || echo "")
            if [ -n "$JIFFIES" ] && [ -n "$PREV_JIFFIES" ]; then
                CPU=$(awk -v d="$((JIFFIES - PREV_JIFFIES))" -v t="$CLK_TCK" -v i="$INTERVAL" \
                      'BEGIN{printf "%.1f", (d/t)/i*100}')
            else
                CPU="?"
            fi
            PREV_JIFFIES="$JIFFIES"
            echo "  [${ELAPSED}s] RSS: ${RSS} KB, CPU: ${CPU}%"
        fi

        if [ "$TIMEOUT" -gt 0 ] && [ "$ELAPSED" -ge "$TIMEOUT" ]; then
            echo ""
            echo "=== Timeout reached (${TIMEOUT}s) — killing Fooyin ==="
            RSS=$(ps -o rss= -p "$FOY_PID" 2>/dev/null | tr -d ' ' || echo "?")
            echo "  Final: RSS: ${RSS} KB"
            break
        fi
    done

    cleanup
    echo "=== Fooyin terminated ==="
fi
