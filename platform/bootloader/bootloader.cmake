# First-stage bootloader: verifies the Ed25519-signed image staged in W25Q flash,
# keeps a backup, installs, and rolls back after failed trial boots.
set(_bl "${FW_ROOT}/platform/bootloader")

# The public verification key is compiled in. Empty gives a bootloader that
# refuses every image (fine for development, never for a release).
set(OTA_SIGNING_PUBLIC_KEY_HEX "$ENV{OTA_SIGNING_PUBLIC_KEY_HEX}" CACHE STRING "Ed25519 public key, 64 hex characters")

set(FW_BOOT powerlytics_bootloader)
add_executable(${FW_BOOT}
  "${_bl}/Startup/startup_stm32f407vetx_boot.s"
  "${_bl}/Src/bootloader.c"
  "${_bl}/Src/ota_signature.c"
  "${FW_ROOT}/platform/core/src/sha256.c"
  "${FW_ROOT}/vendor/monocypher/monocypher.c"
  "${FW_ROOT}/vendor/monocypher/monocypher-ed25519.c"
)
set_target_properties(${FW_BOOT} PROPERTIES SUFFIX ".elf")
target_include_directories(${FW_BOOT} PRIVATE
  ${FW_CMSIS_INCLUDES}
  "${FW_ROOT}/platform/core/include"
  "${FW_ROOT}/platform/ota/include"
  "${FW_ROOT}/vendor/monocypher"
  "${_bl}/Inc"
)
target_compile_definitions(${FW_BOOT} PRIVATE
  STM32F407xx
  OTA_SIGNING_PUBLIC_KEY_HEX="${OTA_SIGNING_PUBLIC_KEY_HEX}"
  OTA_DEVICE_MODEL="${FW_TARGET}"
  ${FW_BOOT_DEFINES}
)
# Soft-float, size-optimised, warnings are errors.
target_compile_options(${FW_BOOT} PRIVATE
  -mcpu=cortex-m4 -mthumb -std=gnu11 -Os -ffunction-sections -fdata-sections -Wall -Wextra -Werror
)
target_link_options(${FW_BOOT} PRIVATE
  -mcpu=cortex-m4 -mthumb
  -T${FW_BOOT_LINKER_SCRIPT}
  -Wl,-Map=$<TARGET_FILE_DIR:${FW_BOOT}>/${FW_BOOT}.map
  -Wl,--gc-sections
  --specs=nano.specs --specs=nosys.specs
)
set_property(TARGET ${FW_BOOT} APPEND PROPERTY LINK_DEPENDS "${FW_BOOT_LINKER_SCRIPT}")
fw_add_images(${FW_BOOT})
