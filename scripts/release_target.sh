#!/usr/bin/env bash
# Works out what a firmware release is, from the tag (push of <product>/<variant>/v<version>) or the manual
# inputs, and prints it as KEY=VALUE lines for $GITHUB_ENV:
#   PRODUCT VARIANT FIRMWARE_VERSION FW_TARGET BOARD_SLUG DEVICE_MODEL_ID BACKEND_API_URL
# Refuses a variant that does not exist or is marked broken, and a version that is not the one in the
# product's app_firmware.h. Inputs (environment): GITHUB_EVENT_NAME, GITHUB_REF_NAME, INPUT_PRODUCT,
# INPUT_VARIANT, INPUT_VERSION, INPUT_MODEL_ID, BACKEND_API_URL_<PRODUCT> (upper case, - as _).
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
fail() { echo "::error::$*" >&2; exit 1; }

if [[ "${GITHUB_EVENT_NAME:-}" == "push" ]]; then
  IFS=/ read -r product variant tag_version extra <<< "${GITHUB_REF_NAME:-}"
  [[ -n "${product:-}" && -n "${variant:-}" && "${tag_version:-}" == v* && -z "${extra:-}" ]] ||
    fail "Release tags are <product>/<variant>/v<version>, got ${GITHUB_REF_NAME:-}"
  version="${tag_version#v}"
  model_id=""
else
  product="${INPUT_PRODUCT:-}"; variant="${INPUT_VARIANT:-}"; version="${INPUT_VERSION:-}"; model_id="${INPUT_MODEL_ID:-}"
fi

variant_file="${ROOT}/products/${product}/variants/${variant}/variant.cmake"
[[ "${product}" =~ ^[a-z0-9-]+$ && "${variant}" =~ ^[a-z0-9-]+$ && -f "${variant_file}" ]] ||
  fail "No variant ${variant} for product ${product}"
! grep -q '^# status: broken' "${variant_file}" || fail "${product} ${variant} is marked broken in its variant.cmake"
[[ -z "${model_id}" || "${model_id}" =~ ^[a-fA-F0-9]{24}$ ]] || fail "device_model_id must be a MongoDB ObjectId"

cmake_value() { sed -n "s/^set($1[[:space:]][[:space:]]*\([^[:space:])]*\).*/\1/p" "${variant_file}" | head -n 1; }
target="$(cmake_value FW_TARGET)"
board="$(cmake_value FW_BOARD)"
[[ -n "${target}" && -n "${board}" ]] || fail "${variant_file} must set FW_TARGET and FW_BOARD"

header="${ROOT}/products/${product}/include/app_firmware.h"
header_version="$(sed -n 's/^#define APP_FIRMWARE_VERSION[[:space:]]*"\([^"]*\)".*/\1/p' "${header}" | head -n 1)"
[[ "${version}" == "${header_version}" ]] ||
  fail "Release version ${version} is not APP_FIRMWARE_VERSION in products/${product}/include/app_firmware.h (${header_version})"

backend_var="BACKEND_API_URL_$(tr 'a-z-' 'A-Z_' <<< "${product}")"
backend="${!backend_var:-}"
[[ -n "${backend}" ]] || fail "Missing the ${product} backend URL (GitHub Actions secret for ${backend_var})"

echo "PRODUCT=${product}"
echo "VARIANT=${variant}"
echo "FIRMWARE_VERSION=${version}"
echo "FW_TARGET=${target}"
echo "BOARD_SLUG=${board}"
echo "DEVICE_MODEL_ID=${model_id}"
echo "BACKEND_API_URL=${backend}"
echo "Release ${product} ${variant} ${version}: firmware target ${target}, board ${board}" >&2
