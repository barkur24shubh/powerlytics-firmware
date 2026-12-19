# The application image: platform + the variant's profile + the product's hardware, in that link order.
# Phase 1 kept the old STM32CubeIDE link order to prove a byte-identical image; from phase 2 the image
# changes on purpose and the golden host tests (tests/host) are the proof that behaviour did not.
set(_p "${FW_ROOT}/platform")
set(FW_PLATFORM_SOURCES
  "${_p}/drivers/src/w25q16.c"
  "${_p}/core/src/app_debug_led.c"
  "${_p}/core/src/app_config_store.c"
  "${_p}/core/src/app_gateway_platform.c"
  "${_p}/core/src/app_identity.c"
  "${_p}/core/src/app_identity_core.c"
  "${_p}/core/src/app_watchdog.c"
  "${_p}/core/src/debug_uart.c"
  "${_p}/core/src/pub_queue.c"
  "${_p}/core/src/rtc_manager.c"
  "${_p}/core/src/sha256.c"
  "${_p}/io/src/app_board_io.c"
  "${_p}/io/src/app_port_key.c"
  "${_p}/io/src/app_pulse.c"
  "${_p}/io/src/rs4585.c"
  "${_p}/io/src/secondary_adc_link.c"
  "${_p}/modbus/src/modbus_crc.c"
  "${_p}/modbus/src/modbus_rtu.c"
  "${_p}/modbus/src/modbus_rtu_master.c"
  "${_p}/rules/src/app_rule_action.c"
  "${_p}/rules/src/app_rule_eval.c"
  "${_p}/comms/src/comm_manager.c"
  "${_p}/comms/src/connectivity_cellular.c"
  "${_p}/comms/src/connectivity_ethernet.c"
  "${_p}/comms/src/connectivity_manager.c"
  "${_p}/comms/src/connectivity_wifi.c"
  "${_p}/comms/src/modem_handler.c"
  "${_p}/comms/src/modem_urc.c"
  "${_p}/comms/src/mqtt_config.c"
  "${_p}/comms/src/mqtt_handler.c"
  "${_p}/comms/src/uart2_rx_engine.c"
  "${_p}/services/src/app_flash_log.c"
  "${_p}/services/src/app_health.c"
  "${_p}/services/src/app_log.c"
  "${_p}/services/src/app_sd_card.c"
  "${_p}/runtime/src/app_gateway_runtime.c"
)
set(FW_VENDOR_SOURCES
  "${FW_ROOT}/vendor/cjson/cJSON.c"
  "${FW_ROOT}/vendor/fatfs/diskio.c"
  "${FW_ROOT}/vendor/fatfs/ff.c"
  "${FW_ROOT}/vendor/fatfs/ff_gen_drv.c"
  "${FW_ROOT}/vendor/fatfs/ffunicode.c"
)

# The variant's application profile (FW_PROFILE, default points) sets FW_PROFILE_SOURCES and FW_PROFILE_INCLUDES.
include("${FW_ROOT}/profiles/${FW_PROFILE}/profile.cmake")

set(FW_APP_SOURCES
  ${FW_PLATFORM_SOURCES}
  ${FW_PROFILE_SOURCES}
  ${FW_PRODUCT_SOURCES}
  ${FW_HARDWARE_SOURCES}
  ${FW_VENDOR_SOURCES}
)

# The image keeps its historical file name so packaging, OTA tooling and
# release workflows find it where they always have.
set(FW_APP BALCKPILL_BASED_GENERIC_GATEWAY)
add_executable(${FW_APP} ${FW_APP_SOURCES})
set_target_properties(${FW_APP} PROPERTIES SUFFIX ".elf")

target_include_directories(${FW_APP} PRIVATE
  ${FW_PRODUCT_INCLUDES}
  ${FW_HARDWARE_INCLUDES}
  ${FW_PROFILE_INCLUDES}
  ${FW_PLATFORM_INCLUDES}
  ${FW_VENDOR_INCLUDES}
)
target_compile_definitions(${FW_APP} PRIVATE
  DEBUG
  ${FW_MCU_DEFINES}
  ${FW_FEATURE_DEFINES}
  # Variant limits (variant.cmake FW_APP_DEFINES), e.g. Modbus slots: compile definitions, so every file sees the same struct sizes.
  ${FW_APP_DEFINES}
  # The OTA target, the same string the bootloader gets as OTA_DEVICE_MODEL (app_firmware.h: APP_DEVICE_MODEL).
  APP_FW_TARGET="${FW_TARGET}"
)
# Same flags as the STM32CubeIDE "Debug" configuration the units in the field run.
target_compile_options(${FW_APP} PRIVATE
  ${FW_MCU_FLAGS}
  -g3 --specs=nano.specs
  $<$<COMPILE_LANGUAGE:C>:-std=gnu11 -O0 -ffunction-sections -fdata-sections -Wall -fstack-usage>
  $<$<COMPILE_LANGUAGE:ASM>:-x assembler-with-cpp>
)
target_link_options(${FW_APP} PRIVATE
  ${FW_MCU_FLAGS}
  -T${FW_APP_LINKER_SCRIPT}
  --specs=nosys.specs --specs=nano.specs -static
  -Wl,-Map=$<TARGET_FILE_DIR:${FW_APP}>/${FW_APP}.map
  -Wl,--gc-sections
)
target_link_libraries(${FW_APP} PRIVATE -Wl,--start-group c m -Wl,--end-group)
set_property(TARGET ${FW_APP} APPEND PROPERTY LINK_DEPENDS "${FW_APP_LINKER_SCRIPT}")
fw_add_images(${FW_APP})
