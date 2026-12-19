#ifndef APP_FIRMWARE_H
#define APP_FIRMWARE_H

#include "board_profile.h"

/*
 * Device/firmware identity used by telemetry, health, logs and OTA targeting.
 * Update these values intentionally for each production release.
 */
#define APP_FIRMWARE_VERSION       "1.0.29"
#define APP_FIRMWARE_BUILD         "2026-12-17-event-queue"
/* The OTA target (variant.cmake FW_TARGET): reported as device_model and checked against OTA commands,
 * the same string the bootloader verifies signatures with. */
#ifdef APP_FW_TARGET
#define APP_DEVICE_MODEL           APP_FW_TARGET
#else
#define APP_DEVICE_MODEL           BOARD_VARIANT_NAME
#endif
#define APP_OTA_SCHEMA_VERSION     1U

#endif
