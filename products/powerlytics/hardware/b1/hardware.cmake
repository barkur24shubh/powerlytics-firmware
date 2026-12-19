# Powerlytics B1 hardware: STM32F407VE main MCU (+ STM32C031 analog front end, built separately).
# One CubeMX project serves every B1 variant; what differs per variant lives in
# products/<product>/variants/<variant>/board_profile.h. SkyMetric and VidhyutMetrics use this hardware too
# (FW_HARDWARE_PRODUCT powerlytics in their variant.cmake).
#
# This folder: the CubeMX project (.ioc), its generated glue (Core/: start-up, clocks, interrupts,
# HAL MSP, USB CDC, FatFs/SD glue, main.c), the app linker script and the secondary MCU firmware.
# The ST SDK itself (HAL, CMSIS, FreeRTOS, USB device library) is shared in vendor/st/stm32cube-f4.
set(_hw "${CMAKE_CURRENT_LIST_DIR}")
set(_cube "${FW_CUBE_F4}")

set(FW_MCU_FLAGS -mcpu=cortex-m4 -mfpu=fpv4-sp-d16 -mfloat-abi=hard -mthumb)
set(FW_MCU_DEFINES USE_HAL_DRIVER STM32F407xx)
set(FW_APP_LINKER_SCRIPT "${_hw}/STM32F407VETX_FLASH.ld")
set(FW_BOOT_LINKER_SCRIPT "${FW_ROOT}/platform/bootloader/STM32F407VETX_BOOTLOADER.ld")

set(FW_CMSIS_INCLUDES
  "${_cube}/Drivers/CMSIS/Device/ST/STM32F4xx/Include"
  "${_cube}/Drivers/CMSIS/Include"
)
set(FW_HARDWARE_INCLUDES
  "${_hw}/Core/Inc"
  "${_cube}/Drivers/STM32F4xx_HAL_Driver/Inc"
  "${_cube}/Drivers/STM32F4xx_HAL_Driver/Inc/Legacy"
  ${FW_CMSIS_INCLUDES}
  "${_cube}/Middlewares/Third_Party/FreeRTOS/Source/include"
  "${_cube}/Middlewares/Third_Party/FreeRTOS/Source/CMSIS_RTOS_V2"
  "${_cube}/Middlewares/Third_Party/FreeRTOS/Source/portable/GCC/ARM_CM4F"
  "${_cube}/Middlewares/ST/STM32_USB_Device_Library/Core/Inc"
  "${_cube}/Middlewares/ST/STM32_USB_Device_Library/Class/CDC/Inc"
)

set(FW_HARDWARE_GLUE_DIR "${_hw}/Core/Src")
set(FW_HARDWARE_STARTUP "${_hw}/Core/Startup/startup_stm32f407vetx.s")

set(_hal "${_cube}/Drivers/STM32F4xx_HAL_Driver/Src")
set(_rtos "${_cube}/Middlewares/Third_Party/FreeRTOS/Source")
set(_usb "${_cube}/Middlewares/ST/STM32_USB_Device_Library")

set(FW_CUBE_USB_SOURCES
  "${_hal}/stm32f4xx_hal_pcd.c"
  "${_hal}/stm32f4xx_hal_pcd_ex.c"
  "${_hal}/stm32f4xx_ll_usb.c"
  "${_usb}/Core/Src/usbd_core.c"
  "${_usb}/Core/Src/usbd_ctlreq.c"
  "${_usb}/Core/Src/usbd_ioreq.c"
  "${_usb}/Class/CDC/Src/usbd_cdc.c"
)
set(FW_CUBE_HAL_SOURCES
  "${_hal}/stm32f4xx_hal.c"
  "${_hal}/stm32f4xx_hal_adc.c"
  "${_hal}/stm32f4xx_hal_adc_ex.c"
  "${_hal}/stm32f4xx_hal_cortex.c"
  "${_hal}/stm32f4xx_hal_dma.c"
  "${_hal}/stm32f4xx_hal_dma_ex.c"
  "${_hal}/stm32f4xx_hal_exti.c"
  "${_hal}/stm32f4xx_hal_flash.c"
  "${_hal}/stm32f4xx_hal_flash_ex.c"
  "${_hal}/stm32f4xx_hal_flash_ramfunc.c"
  "${_hal}/stm32f4xx_hal_gpio.c"
  "${_hal}/stm32f4xx_hal_pwr.c"
  "${_hal}/stm32f4xx_hal_pwr_ex.c"
  "${_hal}/stm32f4xx_hal_rcc.c"
  "${_hal}/stm32f4xx_hal_rcc_ex.c"
  "${_hal}/stm32f4xx_hal_rtc.c"
  "${_hal}/stm32f4xx_hal_rtc_ex.c"
  "${_hal}/stm32f4xx_hal_sd.c"
  "${_hal}/stm32f4xx_hal_spi.c"
  "${_hal}/stm32f4xx_hal_uart.c"
  "${_hal}/stm32f4xx_ll_adc.c"
  "${_hal}/stm32f4xx_ll_sdmmc.c"
  "${_rtos}/CMSIS_RTOS_V2/cmsis_os2.c"
  "${_rtos}/croutine.c"
  "${_rtos}/event_groups.c"
  "${_rtos}/list.c"
  "${_rtos}/queue.c"
  "${_rtos}/stream_buffer.c"
  "${_rtos}/tasks.c"
  "${_rtos}/timers.c"
  "${_rtos}/portable/GCC/ARM_CM4F/port.c"
  "${_rtos}/portable/MemMang/heap_4.c"
)

# Everything this hardware adds to the image: CubeMX glue (main.c, interrupts, MSP, USB CDC, FatFs/SD), the
# start-up file and the ST SDK sources.
set(_glue "${FW_HARDWARE_GLUE_DIR}")
set(FW_HARDWARE_SOURCES
  "${_glue}/board_b1.c"
  "${_glue}/bsp_driver_sd.c"
  "${_glue}/fatfs.c"
  "${_glue}/fatfs_platform.c"
  "${_glue}/freertos.c"
  "${_glue}/main.c"
  "${_glue}/sd_diskio.c"
  "${_glue}/stm32f4xx_hal_msp.c"
  "${_glue}/stm32f4xx_it.c"
  "${_glue}/syscalls.c"
  "${_glue}/sysmem.c"
  "${_glue}/system_stm32f4xx.c"
  "${_glue}/usb_device.c"
  "${_glue}/usbd_cdc_if.c"
  "${_glue}/usbd_conf.c"
  "${_glue}/usbd_desc.c"
  ${FW_CUBE_USB_SOURCES}
  "${FW_HARDWARE_STARTUP}"
  ${FW_CUBE_HAL_SOURCES}
)
