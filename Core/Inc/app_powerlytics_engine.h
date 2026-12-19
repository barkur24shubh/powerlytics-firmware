#ifndef APP_POWERLYTICS_ENGINE_H
#define APP_POWERLYTICS_ENGINE_H

#include "modbus_config.h"
#include "modbus_rtu_master.h"
#include "w25q16.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void app_powerlytics_engine_init(mbm_t *mbm);
void app_powerlytics_engine_set_flash(W25Q_Handle *flash);
void app_powerlytics_engine_apply_config(const modbus_cfg_t *cfg);
/* reserved_flags of the running config: relay safe states and link-loss minutes. */
uint16_t app_powerlytics_engine_relay_flags(void);
/* Relay states in the last telemetry snapshot; returns 0 before the first. */
uint8_t app_powerlytics_engine_reported_relays(uint8_t *mask);
/* Saves the event seq soon after events (call from the runtime loop). */
void app_powerlytics_engine_seq_service(void);
/* Events dropped since boot because the event queue was full. */
uint32_t app_powerlytics_engine_events_dropped(void);
/* Last telemetry snapshot built for the cloud and its seq; NULL before the first. */
const char *app_powerlytics_engine_last_telemetry(uint32_t *seq);
/* 1 when an outside command may set this relay; 0 while a rule in alarm holds it at the other state. */
uint8_t app_powerlytics_engine_relay_command_allowed(const char *port_key, uint8_t requested);
void app_powerlytics_engine_sample_due(void);

/* Modbus write control (firmware 1.0.25). submit() validates against the stored write point and queues one write for
 * the Modbus task (one at a time); it returns 1 when queued, 0 with *reason set (not_writable, out_of_range,
 * bad_step, busy, slave_offline, unknown_write_point). The write runs between polls; take_result() hands back
 * the outcome once (status "ACKED"/"FAILED", reason, read-back text in screen units) and returns 0 if none is ready. */
uint8_t app_powerlytics_engine_modbus_write_submit(const char *act_id, const char *write_id, double value, const char **reason);
uint8_t app_powerlytics_engine_modbus_write_take_result(char *act_id, size_t id_size, const char **status,
                                                        const char **reason, char *readback, size_t rb_size);
void app_powerlytics_engine_flush_events(void);
void app_powerlytics_engine_di_edge_isr(uint16_t gpio_pin);

const char *app_powerlytics_engine_build_telemetry(void);
uint8_t app_powerlytics_engine_pop_event(char *payload, size_t payload_size);
void app_powerlytics_engine_unpop_event(void);

const char *app_powerlytics_engine_get_device_id(void);
const char *app_powerlytics_engine_get_config_id(void);
const char *app_powerlytics_engine_get_config_hash(void);
const char *app_powerlytics_engine_get_api_key(void);
uint8_t app_powerlytics_engine_has_valid_config(void);
uint32_t app_powerlytics_engine_get_telemetry_interval_ms(void);
uint32_t app_powerlytics_engine_get_sample_interval_ms(void);

float app_powerlytics_calibrate_u32(uint32_t raw, float scale, float offset);
uint32_t app_powerlytics_counter_delta(uint32_t previous, uint32_t current, uint32_t rollover_at);

#ifdef __cplusplus
}
#endif

#endif /* APP_POWERLYTICS_ENGINE_H */
