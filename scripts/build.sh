#!/usr/bin/env bash
# Builds one firmware target (a product variant): app + bootloader, then packages artifacts.
#   scripts/build.sh <product> <variant>        e.g. scripts/build.sh powerlytics b1-v4-c
# Environment:
#   TOOLBIN                     folder with arm-none-eabi-gcc (default: PATH, then STM32CubeIDE's)
#   OTA_SIGNING_PUBLIC_KEY_HEX  key compiled into the bootloader
#   SOURCE_DATE_EPOCH           pins __DATE__/__TIME__ for a reproducible image
#   ARTIFACT_DIR                where artifacts are packaged (default: artifacts/)
#   FW_SKIP_PACKAGE=1           build only
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PRODUCT="${1:-}"
VARIANT="${2:-}"
if [[ -z "${PRODUCT}" || -z "${VARIANT}" ]]; then
  echo "Usage: $0 <product> <variant>   (variants: products/<product>/variants/<variant>/)" >&2
  exit 2
fi
VARIANT_FILE="${ROOT_DIR}/products/${PRODUCT}/variants/${VARIANT}/variant.cmake"
if [[ ! -f "${VARIANT_FILE}" ]]; then
  echo "No variant ${VARIANT} for product ${PRODUCT} (${VARIANT_FILE})" >&2
  exit 2
fi
variant_value() { sed -n "s/^set(${1}[[:space:]]\{1,\}\([^)[:space:]]*\).*/\1/p" "${VARIANT_FILE}" | head -n 1; }

BUILD_DIR="${ROOT_DIR}/build/${PRODUCT}-${VARIANT}"

python3 "${ROOT_DIR}/scripts/generate_ota_ca_header.py"

echo "Building ${PRODUCT} ${VARIANT} (board $(variant_value FW_BOARD))"
cmake -S "${ROOT_DIR}" -B "${BUILD_DIR}" -G "Unix Makefiles" \
  -DFW_PRODUCT="${PRODUCT}" -DFW_VARIANT="${VARIANT}" \
  -DOTA_SIGNING_PUBLIC_KEY_HEX="${OTA_SIGNING_PUBLIC_KEY_HEX:-}"
cmake --build "${BUILD_DIR}" --clean-first -j "$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)"

if [[ "${FW_SKIP_PACKAGE:-0}" == "1" ]]; then
  echo "Built ${PRODUCT} ${VARIANT} in ${BUILD_DIR} (not packaged)"
  exit 0
fi

PRODUCT="${PRODUCT}" BUILD_DIR="${BUILD_DIR}" \
BOARD_SLUG="$(variant_value FW_BOARD)" BOARD_SKU="$(variant_value FW_BOARD_SKU)" \
  "${ROOT_DIR}/scripts/package_current_artifacts.sh"
