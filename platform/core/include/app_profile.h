#ifndef APP_PROFILE_H
#define APP_PROFILE_H

/*
 * The application profile: what the shared firmware asks of the product's application model.
 *
 * The platform (comms, services, runtime) calls only these functions; exactly one profile in the build defines them
 * (profiles/points today, used by Powerlytics and next by SkyMetric and VidhyutMetrics). A product that needs a
 * different model (Pump It Up) supplies its own profile with the same functions, and no shared file changes.
 *
 * Every string returned stays valid until the next call that changes the configuration.
 */

#include "cJSON.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- configuration identity ---- */
uint8_t app_profile_has_valid_config(void);
const char *app_profile_device_id(void);
const char *app_profile_config_id(void);
const char *app_profile_config_hash(void);
const char *app_profile_api_key(void);

/* ---- receiving a configuration (c2d config message, after the platform has checked the envelope and its hash) ---- */
typedef enum {
  APP_PROFILE_STORE_OK = 0,
  APP_PROFILE_STORE_PARSE_FAILED,   /* *reason: the profile's refusal reason, sent back to the platform as is */
  APP_PROFILE_STORE_SAVE_FAILED,
  APP_PROFILE_STORE_RELOAD_FAILED,
  APP_PROFILE_STORE_VERIFY_FAILED,  /* the copy read back from flash is not the one received */
} app_profile_store_result_t;

/* Parses `config` (the envelope's "config" object), saves it to flash and reads it back. Nothing changes in the
 * running configuration until app_profile_activate_stored_config(). */
app_profile_store_result_t app_profile_store_config(cJSON *config, const char *hash, const char *config_id,
                                                    const char **reason);
/* Runs the configuration just stored (the copy read back from flash, never the received bytes). */
void app_profile_activate_stored_config(void);

/* ---- telemetry and events ---- */
uint32_t app_profile_telemetry_interval_ms(void);
const char *app_profile_build_telemetry(void);
/* The last telemetry built and its seq; NULL before the first. */
const char *app_profile_last_telemetry(uint32_t *seq);
uint8_t app_profile_pop_event(char *payload, size_t payload_size);
void app_profile_unpop_event(void);
uint32_t app_profile_events_dropped(void);
/* Housekeeping from the runtime loop (for points: saves the event seq soon after events). */
void app_profile_service(void);

/* ---- outputs the platform drives on the profile's behalf ---- */
/* reserved_flags of the running configuration: relay safe states and link-loss minutes. */
uint16_t app_profile_relay_flags(void);
/* Relay states in the last telemetry; returns 0 before the first. */
uint8_t app_profile_reported_relays(uint8_t *mask);
/* 1 when an outside command may set this relay; 0 while a rule holds it at the other state. */
uint8_t app_profile_relay_command_allowed(const char *port_key, uint8_t requested);
/* Field-bus writes (Modbus for points). submit() returns 1 when queued, 0 with *reason; take_result() hands back
 * a finished write once. */
uint8_t app_profile_write_submit(const char *act_id, const char *write_id, double value, const char **reason);
uint8_t app_profile_write_take_result(char *act_id, size_t id_size, const char **status, const char **reason,
                                      char *readback, size_t rb_size);

#ifdef __cplusplus
}
#endif

#endif /* APP_PROFILE_H */
