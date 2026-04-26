#!/usr/bin/env bash
# Convenience wrapper — delegates to ../flash_all.sh so all per-app
# flash scripts live in one place. Args are passed through verbatim.
exec "$(cd "$(dirname "$0")/.." && pwd)/flash_all.sh" "$@"
