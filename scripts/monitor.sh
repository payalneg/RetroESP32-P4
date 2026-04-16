#!/usr/bin/env bash
# Open IDF serial monitor
#
# Usage:
#   ./scripts/monitor.sh              # auto-detect port, use launcher ELF
#   ./scripts/monitor.sh genesis      # use genesis ELF for symbol decoding
#   ./scripts/monitor.sh -p /dev/...  # explicit port
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"

APP=""
PORT=""
while [ $# -gt 0 ]; do
    case "$1" in
        -p|--port) PORT="$2"; shift 2 ;;
        *) APP="$1"; shift ;;
    esac
done

# Pick project dir for ELF symbol resolution
if [ -z "$APP" ] || [ "$APP" = "launcher" ]; then
    PROJECT="$ROOT/launcher"
else
    PROJECT="$ROOT/apps/$APP"
fi

if [ ! -d "$PROJECT/build" ]; then
    echo "ERROR: No build directory at $PROJECT/build"
    echo "Build the app first: ./scripts/build_${APP:-launcher}.sh"
    exit 1
fi

cd "$PROJECT"

if [ -n "$PORT" ]; then
    idf.py -p "$PORT" monitor
else
    idf.py monitor
fi
