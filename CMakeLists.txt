# Banana Pin device firmware.
#
# One build = one target = one product variant:
#   cmake --preset powerlytics-b1-v4-c && cmake --build --preset powerlytics-b1-v4-c
#
# Layers (a lower layer never includes a higher one):
#   vendor/     third-party code, unchanged (ST Cube SDKs, FreeRTOS, FatFs, cJSON, monocypher)
#   platform/   shared by every product: core, comms, OTA + bootloader, I/O, Modbus, rules, runtime
#   profiles/   a reusable application model; points = the generic point contract (cloud: buildWireConfig)
#   products/   one folder per product, and everything that belongs to it:
#                 include/    identity and version (app_firmware.h)
#                 hardware/   the boards it ships on: CubeMX project, start-up, linker scripts, secondary MCU
#                 variants/   one folder per variant: variant.cmake + board_profile.h (pins, channel counts)
#                 release-notes/
cmake_minimum_required(VERSION 3.22)

if(NOT CMAKE_TOOLCHAIN_FILE)
  set(CMAKE_TOOLCHAIN_FILE "${CMAKE_CURRENT_LIST_DIR}/cmake/arm-none-eabi.cmake")
endif()
# Flags are set per target; an empty build type keeps CMake from adding its own -O/-g.
set(CMAKE_BUILD_TYPE "" CACHE STRING "Unused: flags are set per target" FORCE)

project(bananapin_firmware C ASM)

set(FW_PRODUCT "" CACHE STRING "Product folder under products/, e.g. powerlytics")
set(FW_VARIANT "" CACHE STRING "Variant folder under products/<product>/variants/, e.g. b1-v4-c")
if(NOT FW_PRODUCT OR NOT FW_VARIANT)
  message(FATAL_ERROR "Set FW_PRODUCT and FW_VARIANT (or use a preset from CMakePresets.json)")
endif()

set(FW_ROOT "${CMAKE_CURRENT_LIST_DIR}")
set(FW_PRODUCT_DIR "${FW_ROOT}/products/${FW_PRODUCT}")
set(FW_VARIANT_DIR "${FW_PRODUCT_DIR}/variants/${FW_VARIANT}")
set(_variant_file "${FW_VARIANT_DIR}/variant.cmake")
if(NOT EXISTS "${_variant_file}")
  message(FATAL_ERROR "No variant ${FW_VARIANT} for product ${FW_PRODUCT}: ${_variant_file} is missing")
endif()

# The variant names the product hardware it is built on and the identity compiled into the image:
#   FW_HARDWARE       folder under products/<FW_HARDWARE_PRODUCT>/hardware/  (b1)
#   FW_HARDWARE_PRODUCT  product whose hardware folder the variant uses (default: its own product;
#                     SkyMetric and VidhyutMetrics ship on Powerlytics' B1 PCB)
#   FW_BOARD          board slug                                  (b1-v4-c)
#   FW_BOARD_SKU      SKU                                         (B1-V4-C)
#   FW_TARGET         OTA target compiled into app and bootloader; must match the DeviceModel's firmwareTarget
#   FW_BOOT_DEFINES   board facts the bootloader needs (optional)
#   FW_PROFILE        application profile under profiles/ (default points)
#   FW_APP_DEFINES    app compile definitions that size the stored config or buffers (optional, e.g. MODBUS_MAX_SLAVES=2U)
#   FW_FEATURES       optional features compiled in, e.g. "MODBUS;SD_LOG" (see cmake/features.cmake)
set(FW_PROFILE points)
set(FW_PRODUCT_SOURCES "")
unset(FW_FEATURES)
unset(FW_APP_DEFINES)
unset(FW_HARDWARE_PRODUCT)
include("${_variant_file}")
foreach(_v FW_HARDWARE FW_BOARD FW_BOARD_SKU FW_TARGET)
  if(NOT ${_v})
    message(FATAL_ERROR "${_variant_file} must set ${_v}")
  endif()
endforeach()

if(NOT FW_TARGET MATCHES "^[a-z0-9]+(-[a-z0-9]+)*$" OR FW_TARGET MATCHES "^.{32,}$")
  message(FATAL_ERROR "FW_TARGET ${FW_TARGET} must be lowercase words joined by '-', under 32 characters (the cloud's firmwareTarget rule)")
endif()
if(NOT EXISTS "${FW_PRODUCT_DIR}/include/app_firmware.h")
  message(FATAL_ERROR "products/${FW_PRODUCT}/include/app_firmware.h is missing (the product's version and identity)")
endif()
if(NOT FW_HARDWARE_PRODUCT)
  set(FW_HARDWARE_PRODUCT "${FW_PRODUCT}")
endif()
set(_hardware_file "${FW_ROOT}/products/${FW_HARDWARE_PRODUCT}/hardware/${FW_HARDWARE}/hardware.cmake")
if(NOT EXISTS "${_hardware_file}")
  message(FATAL_ERROR "No hardware ${FW_HARDWARE} for ${FW_PRODUCT} ${FW_VARIANT}: ${_hardware_file} is missing")
endif()
include("${FW_ROOT}/cmake/features.cmake")
include("${FW_ROOT}/cmake/firmware.cmake")
include("${_hardware_file}")
include("${FW_ROOT}/cmake/app.cmake")
include("${FW_ROOT}/platform/bootloader/bootloader.cmake")

message(STATUS "Firmware: product=${FW_PRODUCT} variant=${FW_VARIANT} board=${FW_BOARD} target=${FW_TARGET} profile=${FW_PROFILE} features=${FW_FEATURES}")
