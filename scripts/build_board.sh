#!/usr/bin/env bash
# Kept for existing habits and workflows: builds the Powerlytics variant on <board>.
#   scripts/build_board.sh b1-v4-c   ==   scripts/build.sh powerlytics b1-v4-c
set -euo pipefail
ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
exec "${ROOT_DIR}/scripts/build.sh" powerlytics "${1:-b1-beta-c}"
