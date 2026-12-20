#!/usr/bin/env bash
# Runs every host (PC) test of the firmware: logic that does not need the MCU.
#   tests/host/run.sh
# Needs a C compiler (cc) and node (for the OTA signature contract check).
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
OUT="$(mktemp -d)"
trap 'rm -rf "${OUT}"' EXIT
CC="${CC:-cc}"
failed=0

run() { # run <name> <command...>
  local name="$1"; shift
  if "$@" > "${OUT}/${name}.log" 2>&1; then
    echo "PASS  ${name}"
  else
    echo "FAIL  ${name}"; sed 's/^/      /' "${OUT}/${name}.log"; failed=1
    # In GitHub Actions, also as an annotation: readable on the run page without opening the log.
    if [[ -n "${GITHUB_ACTIONS:-}" ]]; then
      echo "::error title=host test ${name} failed::$(tail -c 3000 "${OUT}/${name}.log" | sed 's/%/%25/g' | awk 'BEGIN{ORS="%0A"} {print}')"
    fi
  fi
}

build_and_run() { # build_and_run <name> <cc args...>
  local name="$1"; shift
  run "${name}" bash -c "\"${CC}\" $* -o \"${OUT}/${name}\" && \"${OUT}/${name}\""
}

build_and_run rule_eval    "-std=c11 -Wall -Wextra -I'${ROOT}/platform/rules/include' '${ROOT}/tests/host/rule_eval_host_test.c' '${ROOT}/platform/rules/src/app_rule_eval.c' -lm"
build_and_run rule_action  "-std=c11 -Wall -Wextra -I'${ROOT}/platform/rules/include' '${ROOT}/tests/host/rule_action_host_test.c' '${ROOT}/platform/rules/src/app_rule_action.c'"
build_and_run port_key     "-std=c11 -Wall -Wextra -I'${ROOT}/platform/io/include' '${ROOT}/tests/host/port_key_host_test.c' '${ROOT}/platform/io/src/app_port_key.c'"
build_and_run identity     "-std=c11 -Wall -Wextra -I'${ROOT}/platform/core/include' '${ROOT}/tests/host/identity_host_test.c' '${ROOT}/platform/core/src/app_identity_core.c'"
build_and_run config_store "-std=c11 -Wall -Wextra -I'${ROOT}/tests/host/stubs' -I'${ROOT}/platform/drivers/include' -I'${ROOT}/platform/core/include' '${ROOT}/tests/host/config_store_host_test.c' '${ROOT}/platform/core/src/app_config_store.c'"
build_and_run sha256       "-std=c11 -Wall -Wextra -I'${ROOT}/platform/core/include' '${ROOT}/tests/host/sha256_host_test.c' '${ROOT}/platform/core/src/sha256.c'"
build_and_run mb_plan      "-std=c11 -Wall -Wextra -I'${ROOT}/profiles/points/include' -I'${ROOT}/products/powerlytics/variants/b1-v4-c' -I'${ROOT}/products/powerlytics/include' -I'${ROOT}/platform/rules/include' -I'${ROOT}/tests/host/stubs' '${ROOT}/tests/host/mb_plan_host_test.c' '${ROOT}/profiles/points/src/mb_plan.c'"

# OTA signature: the device's Ed25519 check against the message the release workflow signs.
run ota_signature bash -c "\"${CC}\" -std=c11 -O2 -Wall -Wextra \
  -I'${ROOT}/vendor/monocypher' -I'${ROOT}/platform/bootloader/Inc' \
  '${ROOT}/tests/host/ota_signature_host_test.c' '${ROOT}/platform/bootloader/Src/ota_signature.c' \
  '${ROOT}/vendor/monocypher/monocypher.c' '${ROOT}/vendor/monocypher/monocypher-ed25519.c' \
  -o '${OUT}/ota_signature' && node '${ROOT}/tests/host/test_ota_signature.mjs' '${OUT}/ota_signature'"

# Points profile golden: parsing, stored configuration, telemetry, events, rules, Modbus (fake hardware).
run points_golden "${ROOT}/tests/host/points_golden.sh"
# The same for the VidhyutMetrics Modbus-only variant's limits (products/vidhyut-metrics/variants/b1-v4-c-modbus).
run points_golden_modbus env POINTS_GOLDEN=points-modbus \
  POINTS_DEFINES="-DMODBUS_MAX_SLAVES=2U -DMODBUS_MAX_READS_PER_SLAVE=20U -DPOWERLYTICS_MAX_POINTS=4U -DENGINE_JSON_MAX=9216U -DENGINE_EVENT_SLOTS=6U -DFW_FEATURE_IO_POINTS=0" \
  "${ROOT}/tests/host/points_golden.sh"
# Every MQTT topic and JSON field name the firmware writes.
run contract_strings python3 "${ROOT}/tests/host/contract_strings.py"
# The release workflow's tag and version checks, and that every firmware target is unique.
run release_target "${ROOT}/tests/host/release_target_test.sh"
run unique_targets python3 "${ROOT}/scripts/check_targets.py"

exit "${failed}"
