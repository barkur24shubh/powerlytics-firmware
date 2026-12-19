#!/usr/bin/env bash
# The release workflow's target resolution (scripts/release_target.sh): tags and inputs that must pass and fail.
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
S="${ROOT}/scripts/release_target.sh"
version="$(sed -n 's/^#define APP_FIRMWARE_VERSION[[:space:]]*"\([^"]*\)".*/\1/p' "${ROOT}/products/powerlytics/include/app_firmware.h")"
fails=0
expect_ok() { local out; if ! out="$(env -i PATH="$PATH" BACKEND_API_URL_POWERLYTICS=https://api.example.invalid "$@" bash "$S" 2>/dev/null)"; then echo "FAIL (refused) $*"; fails=1; return; fi
  grep -q "^FW_TARGET=b1-v4-c$" <<< "$out" && grep -q "^PRODUCT=powerlytics$" <<< "$out" && grep -q "^FIRMWARE_VERSION=${version}$" <<< "$out" || { echo "FAIL (output) $*: $out"; fails=1; }; }
expect_fail() { if env -i PATH="$PATH" BACKEND_API_URL_POWERLYTICS=https://api.example.invalid "$@" bash "$S" >/dev/null 2>&1; then echo "FAIL (accepted) $*"; fails=1; fi; }
expect_ok   GITHUB_EVENT_NAME=push GITHUB_REF_NAME="powerlytics/b1-v4-c/v${version}"
expect_ok   GITHUB_EVENT_NAME=workflow_dispatch INPUT_PRODUCT=powerlytics INPUT_VARIANT=b1-v4-c INPUT_VERSION="${version}"
expect_fail GITHUB_EVENT_NAME=push GITHUB_REF_NAME="powerlytics/b1-v4-c/v9.9.9"
expect_fail GITHUB_EVENT_NAME=push GITHUB_REF_NAME="powerlytics/b1-beta-c/v${version}"
expect_fail GITHUB_EVENT_NAME=push GITHUB_REF_NAME="powerlytics/b1-v9-x/v${version}"
expect_fail GITHUB_EVENT_NAME=push GITHUB_REF_NAME="powerlytics/v${version}"
expect_fail GITHUB_EVENT_NAME=push GITHUB_REF_NAME="../b1-v4-c/v${version}"
expect_fail GITHUB_EVENT_NAME=workflow_dispatch INPUT_PRODUCT=powerlytics INPUT_VARIANT=b1-v4-c INPUT_VERSION="${version}" INPUT_MODEL_ID=nope
if env -i PATH="$PATH" GITHUB_EVENT_NAME=push GITHUB_REF_NAME="powerlytics/b1-v4-c/v${version}" bash "$S" >/dev/null 2>&1; then echo "FAIL (no backend URL accepted)"; fails=1; fi
[[ $fails == 0 ]] && echo "release target ok"
exit $fails
