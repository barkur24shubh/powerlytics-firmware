#!/usr/bin/env bash
# Lists every firmware target as "<product> <variant>", one per line.
#   scripts/targets.sh            all targets
#   scripts/targets.sh --buildable  only targets expected to build (variant.cmake has no "# status: broken")
set -euo pipefail
ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
for f in "${ROOT_DIR}"/products/*/variants/*/variant.cmake; do
  [[ -e "${f}" ]] || continue
  if [[ "${1:-}" == "--buildable" ]] && grep -q '^# status: broken' "${f}"; then continue; fi
  variant_dir="$(dirname "${f}")"
  product="$(basename "$(dirname "$(dirname "${variant_dir}")")")"
  echo "${product} $(basename "${variant_dir}")"
done
