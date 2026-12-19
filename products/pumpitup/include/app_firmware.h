#ifndef APP_FIRMWARE_H
#define APP_FIRMWARE_H

#include "board_profile.h"

/* Pump It Up firmware identity: its own version. Not buildable yet (see products/pumpitup/README.md). */
#define APP_FIRMWARE_VERSION       "0.1.0"
#define APP_FIRMWARE_BUILD         "2026-12-19-skeleton"
#ifdef APP_FW_TARGET
#define APP_DEVICE_MODEL           APP_FW_TARGET
#else
#define APP_DEVICE_MODEL           BOARD_VARIANT_NAME
#endif
#define APP_OTA_SCHEMA_VERSION     1U

#endif
