#ifndef APP_BOARD_H
#define APP_BOARD_H

/*
 * The board interface: what shared firmware needs from the product's hardware and never reaches directly.
 *
 * Each products/<p>/hardware/<hw>/ implements it next to its CubeMX glue (board_<hw>.c), so shared code
 * includes neither main.h nor the USB, FatFs or register headers of one MCU board. board_profile.h (the
 * variant's pins and channel counts) comes with it.
 */

#include "stm32f4xx_hal.h"
#include "board_profile.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- debug console (USB CDC on B1) ---- */
/* 1 when a host has the console open. */
uint8_t app_board_console_ready(void);
/* Sends without blocking; drops the text when the link is busy. */
void app_board_console_send(const uint8_t *data, uint16_t length);

/* ---- SD card file system (FatFs) ---- */
/* The FatFs work area and the logical drive path ("0:/") the hardware links the SD driver to. */
void *app_board_sd_fs(void);
const char *app_board_sd_path(void);

/* ---- retained RAM: survives a reset, not a power cut (F4 backup SRAM, 4 KB) ---- */
void *app_board_retained_ram(uint32_t size);

/* ---- digital input edge interrupts, one line per GPIO pin ---- */
/* Masks the line (called from its ISR to keep bounce out). */
void app_board_input_irq_mask(uint16_t gpio_pin);
/* Clears what arrived while masked and enables the line again. */
void app_board_input_irq_rearm(uint16_t gpio_pin);

#ifdef __cplusplus
}
#endif

#endif /* APP_BOARD_H */
