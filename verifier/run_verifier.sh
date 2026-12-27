#!/usr/bin/env bash
# Usage: run_verifier.sh [submission-dir] [extra verify.py args...]
# Default submission is ../starter relative to this script.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
SUB="${1:-$HERE/../starter}"
if [ "$#" -gt 0 ]; then shift; fi
exec python3 "$HERE/verify.py" --submission "$SUB" "$@"
