# VidhyutMetrics Modbus gateway on the B1-V4-C PCB: energy meters on the one RS485 port, nothing else.
# The board's analog inputs, digital inputs and relays are not used (IO_POINTS off), which frees the memory for
# 2 meters x 20 reads. Exists only in VidhyutMetrics: no other product builds this variant.
set(FW_HARDWARE_PRODUCT powerlytics) # the B1 hardware folder lives with Powerlytics, which designed it
set(FW_HARDWARE  b1)
set(FW_BOARD     b1-v4-c)
set(FW_BOARD_SKU B1-V4-C)
# The DeviceModel of this variant must carry firmwareTarget vidhyut-metrics-b1-v4-c-modbus.
set(FW_TARGET    vidhyut-metrics-b1-v4-c-modbus)
set(FW_BOOT_DEFINES BOOT_W25Q_CS_PORT=GPIOD BOOT_W25Q_CS_PORT_EN=RCC_AHB1ENR_GPIODEN BOOT_W25Q_CS_PIN=7U)
set(FW_FEATURES SD_LOG)  # IO_POINTS off
# Stored config: 2 slaves x 20 reads, 4 points (MI_1 and spares). A configuration of the Powerlytics layout is not loaded.
# Receive and telemetry paths sized for 2 x 20 MFM384 reads: the configuration is about 9.5 KB and telemetry about
# 8.3 KB (some 190 bytes a read). The modem takes at most 10240 bytes a message either way. The 64 KB CCM RAM holds
# the RTOS heap and these buffers; the event queue gives up half its slots for the room (no input or relay events here).
set(FW_APP_DEFINES
  MODBUS_MAX_SLAVES=2U
  MODBUS_MAX_READS_PER_SLAVE=20U
  POWERLYTICS_MAX_POINTS=4U
  MQTT_MAX_PAYLOAD=11264U
  ENGINE_JSON_MAX=9216U
  ENGINE_EVENT_SLOTS=6U
  MODEM_URC_QUEUE_BYTES=12288U
)
