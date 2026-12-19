# VidhyutMetrics on the B1-V4-C PCB: the same board as Powerlytics B1-V4-C (10 AI, 6 DI, 2 pulse inputs, 2 relays,
# 1 RS485, cellular), running the points profile with VidhyutMetrics's own version and OTA target.
# Not yet installed on any VidhyutMetrics unit: build-checked only, not validated on hardware.
set(FW_HARDWARE_PRODUCT powerlytics) # the B1 hardware folder lives with Powerlytics, which designed it
set(FW_HARDWARE  b1)
set(FW_BOARD     b1-v4-c)
set(FW_BOARD_SKU B1-V4-C)
# Product-qualified OTA target: a DeviceModel of VidhyutMetrics must carry firmwareTarget vidhyut-metrics-b1-v4-c, so a
# Powerlytics image can never be installed on a VidhyutMetrics unit (or the other way round).
set(FW_TARGET    vidhyut-metrics-b1-v4-c)
set(FW_BOOT_DEFINES BOOT_W25Q_CS_PORT=GPIOD BOOT_W25Q_CS_PORT_EN=RCC_AHB1ENR_GPIODEN BOOT_W25Q_CS_PIN=7U)
