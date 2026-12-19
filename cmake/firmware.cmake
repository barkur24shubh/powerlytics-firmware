# Shared helpers and the include folders of every layer.

# Include folders, lowest layer first. Header names are unique across the tree,
# so the order only matters for readability.
set(FW_CUBE_F4 "${FW_ROOT}/vendor/st/stm32cube-f4")
set(FW_VENDOR_INCLUDES
  "${FW_ROOT}/vendor/cjson"
  "${FW_ROOT}/vendor/fatfs"
  "${FW_ROOT}/vendor/monocypher"
)
set(FW_PLATFORM_INCLUDES
  "${FW_ROOT}/platform/drivers/include"
  "${FW_ROOT}/platform/core/include"
  "${FW_ROOT}/platform/services/include"
  "${FW_ROOT}/platform/runtime/include"
  "${FW_ROOT}/platform/comms/include"
  "${FW_ROOT}/platform/ota/include"
  "${FW_ROOT}/platform/io/include"
  "${FW_ROOT}/platform/modbus/include"
  "${FW_ROOT}/platform/rules/include"
)
# The variant folder comes first: its board_profile.h is the one every layer includes.
set(FW_PRODUCT_INCLUDES
  "${FW_VARIANT_DIR}"
  "${FW_PRODUCT_DIR}/include"
)

# Adds <target>.bin and <target>.hex next to the ELF, then prints the size.
function(fw_add_images target)
  add_custom_command(TARGET ${target} POST_BUILD
    COMMAND "${CMAKE_OBJCOPY}" -O binary "$<TARGET_FILE:${target}>" "$<TARGET_FILE_DIR:${target}>/${target}.bin"
    COMMAND "${CMAKE_OBJCOPY}" -O ihex "$<TARGET_FILE:${target}>" "$<TARGET_FILE_DIR:${target}>/${target}.hex"
    COMMAND "${CMAKE_SIZE}" "$<TARGET_FILE:${target}>"
    VERBATIM)
endfunction()
