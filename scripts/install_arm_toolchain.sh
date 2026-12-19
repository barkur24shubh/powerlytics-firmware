#!/usr/bin/env bash
# Installs the pinned Arm GNU toolchain for CI and releases, and puts it on the PATH.
#   scripts/install_arm_toolchain.sh            (Linux x86_64 runners)
#
# Pinned to 13.3.rel1, the GCC version of the STM32CubeIDE tools the units in the field are built with.
# The distribution's arm-none-eabi-gcc is not used: Ubuntu's GCC 14 makes the -O0 app about 4.6 KB larger,
# and it no longer fits below the config sector at 0x08060000. The archive is checked against Arm's
# published SHA-256 before it is unpacked.
set -euo pipefail
VERSION="13.3.rel1"
NAME="arm-gnu-toolchain-${VERSION}-x86_64-arm-none-eabi"
URL="https://developer.arm.com/-/media/Files/downloads/gnu/${VERSION}/binrel/${NAME}.tar.xz"
SHA256="95c011cee430e64dd6087c75c800f04b9c49832cc1000127a92a97f9c8d83af4"
DEST="${RUNNER_TEMP:-/tmp}/arm-toolchain"

if [[ ! -x "${DEST}/${NAME}/bin/arm-none-eabi-gcc" ]]; then
  mkdir -p "${DEST}"
  curl --fail --silent --show-error --location --retry 3 -o "${DEST}/${NAME}.tar.xz" "${URL}"
  echo "${SHA256}  ${DEST}/${NAME}.tar.xz" | sha256sum -c -
  tar -xJf "${DEST}/${NAME}.tar.xz" -C "${DEST}"
  rm -f "${DEST}/${NAME}.tar.xz"
fi
bin="${DEST}/${NAME}/bin"
"${bin}/arm-none-eabi-gcc" --version | head -n 1
if [[ -n "${GITHUB_PATH:-}" ]]; then echo "${bin}" >> "${GITHUB_PATH}"; fi
if [[ -n "${GITHUB_ENV:-}" ]]; then echo "TOOLBIN=${bin}" >> "${GITHUB_ENV}"; fi
