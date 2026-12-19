#ifndef POINTS_FAKES_H
#define POINTS_FAKES_H

#include "stm32f4xx_hal.h"
#include "w25q16.h"
#include <stdint.h>
#include <stdio.h>

extern uint32_t host_tick;
extern uint8_t host_di[8];
extern uint32_t host_ai_mv[10];
extern uint32_t host_pulse_total[2];
extern uint32_t host_pulse_delta[2];
extern uint8_t host_relay[8];
extern uint8_t host_flash[W25Q_TOTAL_SIZE];
extern uint8_t host_internal_cfg[16384];
extern FILE *host_out;

void host_reset_flash(void);

#endif
