/* The board interface (platform/core/include/app_board.h) on the Powerlytics B1 hardware: STM32F407 with the
 * debug console on USB CDC, the SD card through CubeMX FatFs, backup SRAM, and EXTI lines for the inputs. */
#include "app_board.h"

#include "fatfs.h"
#include "usb_device.h"
#include "usbd_cdc_if.h"

uint8_t app_board_console_ready(void)
{
  return (hUsbDeviceFS.dev_state == USBD_STATE_CONFIGURED) ? 1U : 0U;
}

void app_board_console_send(const uint8_t *data, uint16_t length)
{
  (void)CDC_Transmit_FS((uint8_t *)data, length);
}

void *app_board_sd_fs(void)
{
  return &SDFatFS;
}

const char *app_board_sd_path(void)
{
  return SDPath;
}

void *app_board_retained_ram(uint32_t size)
{
  static uint8_t ready;
  if (size > 4096U) return NULL;
  if (!ready) {
    __HAL_RCC_PWR_CLK_ENABLE();
    HAL_PWR_EnableBkUpAccess();
    __HAL_RCC_BKPSRAM_CLK_ENABLE();
    (void)HAL_PWREx_EnableBkUpReg();
    ready = 1U;
  }
  return (void *)BKPSRAM_BASE;
}

void app_board_input_irq_mask(uint16_t gpio_pin)
{
  EXTI->IMR &= ~(uint32_t)gpio_pin;
}

void app_board_input_irq_rearm(uint16_t gpio_pin)
{
  EXTI->PR = gpio_pin;
  EXTI->IMR |= gpio_pin;
}
