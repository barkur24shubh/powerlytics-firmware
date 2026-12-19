#!/usr/bin/env bash
# Prints the firmware targets ("<product> <variant>") a change can affect.
#   scripts/affected_targets.sh <base-ref> [<head-ref>]
#
#   products/<p>/hardware/<h>/** -> every target built on that hardware, in any product
#                                   (SkyMetric and VidhyutMetrics use products/powerlytics/hardware/b1)
#   products/<p>/**              -> every target of product <p> (its variants, version), and every target
#                                   built on <p>'s hardware (they include its board profiles)
#   platform/ profiles/ vendor/ cmake/ CMakeLists.txt CMakePresets.json
#   scripts/ (build tooling), .github/workflows/ -> every target
#   anything else (docs, tests/host, artifacts) -> no firmware target
set -euo pipefail
ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BASE="${1:?usage: $0 <base-ref> [<head-ref>]}"
HEAD="${2:-HEAD}"

all_targets() { "${ROOT_DIR}/scripts/targets.sh" --buildable; }
# "<product> <variant> <hardware-product> <hardware>" for every buildable target.
with_hardware() {
  all_targets | while read -r p v; do
    f="${ROOT_DIR}/products/${p}/variants/${v}/variant.cmake"
    hp="$(sed -n 's/^set(FW_HARDWARE_PRODUCT[[:space:]][[:space:]]*\([^[:space:])]*\).*/\1/p' "${f}" | head -n 1)"
    hw="$(sed -n 's/^set(FW_HARDWARE[[:space:]][[:space:]]*\([^[:space:])]*\).*/\1/p' "${f}" | head -n 1)"
    echo "${p} ${v} ${hp:-${p}} ${hw}"
  done
}

changed="$(git -C "${ROOT_DIR}" diff --name-only "${BASE}" "${HEAD}")"
{
  while IFS= read -r path; do
    [[ -n "${path}" ]] || continue
    case "${path}" in
      products/*/hardware/*)
        hp="$(cut -d/ -f2 <<<"${path}")"; hw="$(cut -d/ -f4 <<<"${path}")"
        with_hardware | awk -v hp="${hp}" -v hw="${hw}" '$3 == hp && $4 == hw { print $1, $2 }'
        ;;
      products/*)
        p="$(cut -d/ -f2 <<<"${path}")"
        with_hardware | awk -v p="${p}" '$1 == p || $3 == p { print $1, $2 }'
        ;;
      platform/*|profiles/*|vendor/*|cmake/*|CMakeLists.txt|CMakePresets.json|scripts/*|.github/workflows/*)
        all_targets
        ;;
    esac
  done <<<"${changed}"
} | sort -u
