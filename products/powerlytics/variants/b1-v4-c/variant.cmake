# Powerlytics B1-V4-C: 10 AI, 6 DI, 2 pulse inputs, 2 relays, 1 RS485, cellular.
# This folder holds everything specific to the variant: this file and board_profile.h (pins, channel counts).
set(FW_HARDWARE  b1)        # products/powerlytics/hardware/b1: the CubeMX project this variant is built on
set(FW_BOARD     b1-v4-c)   # board slug: artifacts/boards/<slug>, release workflow input
set(FW_BOARD_SKU B1-V4-C)
# OTA target compiled into the app (APP_DEVICE_MODEL) and the bootloader (OTA_DEVICE_MODEL); it must
# match the DeviceModel's firmwareTarget. Kept as the board slug because units in the field carry it;
# new products use "<product>-<board>" (scripts/check_targets.py).
set(FW_TARGET    b1-v4-c)
# W25Q chip-select pin the bootloader drives (must match board_profile.h).
set(FW_BOOT_DEFINES BOOT_W25Q_CS_PORT=GPIOD BOOT_W25Q_CS_PORT_EN=RCC_AHB1ENR_GPIODEN BOOT_W25Q_CS_PIN=7U)
