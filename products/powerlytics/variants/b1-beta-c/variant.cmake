# Powerlytics B1-BETA-C (first beta PCB): 10 AI, 8 DI, 5 relays, 1 RS485, cellular.
# status: broken
# Known: the full app build fails here (power-monitor divider constants are missing in board_profile.h).
set(FW_HARDWARE  b1)
set(FW_BOARD     b1-beta-c)
set(FW_BOARD_SKU B1-BETA-C)
set(FW_TARGET    b1-beta-c)
# The bootloader's default W25Q chip-select pin.
set(FW_BOOT_DEFINES "")
