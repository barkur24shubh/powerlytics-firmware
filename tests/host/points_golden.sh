#!/usr/bin/env bash
# Builds the points profile for a PC with fake hardware, runs every configuration fixture through it and compares
# the output with the golden file. A difference is a change in what units send or store: see points_golden_test.c.
#   tests/host/points_golden.sh [output-file]
# A variant with its own limits runs it with POINTS_GOLDEN=<name> and POINTS_DEFINES="-DMODBUS_MAX_SLAVES=2U ...":
# fixtures/<name>/*.json against golden/<name>.txt.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
OUT="${1:-$(mktemp)}"
BIN="$(mktemp)"
CC="${CC:-cc}"
VARIANT="${ROOT}/products/powerlytics/variants/b1-v4-c"
NAME="${POINTS_GOLDEN:-points}"
read -r -a DEFS <<< "${POINTS_DEFINES:-}"
INC=(-I"${ROOT}/tests/host/stubs" -I"${ROOT}/tests/host/fakes" -I"${VARIANT}" -I"${ROOT}/products/powerlytics/include")
for d in "${ROOT}"/profiles/points/include "${ROOT}"/platform/*/include "${ROOT}/vendor/cjson"; do INC+=(-I"$d"); done
SRC=("${ROOT}"/profiles/points/src/*.c "${ROOT}/platform/rules/src/app_rule_eval.c" "${ROOT}/platform/rules/src/app_rule_action.c"
     "${ROOT}/vendor/cjson/cJSON.c" "${ROOT}/tests/host/fakes/points_fakes.c" "${ROOT}/tests/host/points_golden_test.c")
SRC+=("${ROOT}/platform/core/src/app_config_store.c")
# Stack variables start zeroed so struct padding copied into the stored configuration is the same on every run.
"${CC}" -std=gnu11 -O1 -w -fno-strict-aliasing -ftrivial-auto-var-init=zero "${INC[@]}" ${DEFS[@]+"${DEFS[@]}"} \
  -DMODBUS_CFG_FLASH_ADDR='((uintptr_t)host_internal_cfg)' -include "${ROOT}/tests/host/fakes/points_fakes.h" \
  "${SRC[@]}" -lm -o "${BIN}"
"${BIN}" "${ROOT}"/tests/host/fixtures/"${NAME}"/*.json > "${OUT}"
rm -f "${BIN}"
GOLDEN="${ROOT}/tests/host/golden/points_profile.txt"
[[ "${NAME}" == points ]] || GOLDEN="${ROOT}/tests/host/golden/${NAME}.txt"
diff -u "${GOLDEN}" "${OUT}"
