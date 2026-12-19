#ifndef POINTS_PROFILE_H
#define POINTS_PROFILE_H

/* The points profile as the product composes it (main.c): boot-time set-up and the hooks its tasks and interrupts
 * call. The platform reaches the profile only through app_profile.h. */

#include "app_profile.h"
#include "modbus_config.h"
#include "modbus_rtu_master.h"
#include "w25q16.h"

#include <stdint.h>

void points_profile_set_cfg(const modbus_cfg_t *cfg);
void points_profile_set_flash(W25Q_Handle *flash);
void points_profile_init(mbm_t *mbm);
void points_profile_sample_due(void);
void points_profile_flush_events(void);
void points_profile_di_edge_isr(uint16_t gpio_pin);

#endif /* POINTS_PROFILE_H */
