#!/usr/bin/env bash
# Convenience wrapper — delegates to ../build_all.sh so all per-app
# build scripts live in one place. Args are passed through verbatim.
exec "$(cd "$(dirname "$0")/.." && pwd)/build_all.sh" "$@"
