#ifndef APP_FIRMWARE_H
#define APP_FIRMWARE_H

#include "board_profile.h"

/*
 * VidhyutMetrics firmware identity: its own version, independent of the other products.
 * Bump with scripts/set_firmware_version.sh <version> <build-label> vidhyut-metrics; release with a tag
 * vidhyut-metrics/<variant>/v<version> (.github/workflows/upload-firmware-to-r2.yml).
 */
#define APP_FIRMWARE_VERSION       "1.0.1"
#define APP_FIRMWARE_BUILD         "2026-12-20-grouped-modbus-reads"
/* The OTA target (variant.cmake FW_TARGET): reported as device_model and checked against OTA commands,
 * the same string the bootloader verifies signatures with. */
#ifdef APP_FW_TARGET
#define APP_DEVICE_MODEL           APP_FW_TARGET
#else
#define APP_DEVICE_MODEL           BOARD_VARIANT_NAME
#endif
#define APP_OTA_SCHEMA_VERSION     1U

#endif
