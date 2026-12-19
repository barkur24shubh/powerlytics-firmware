/* The points profile behind app_profile.h: the platform's calls go to the points engine and its configuration. */
#include "points_profile.h"

#include "app_identity.h"
#include "debug_uart.h"
#include "modbus_config_json.h"
#include "points_engine.h"

#include <string.h>

void points_profile_set_cfg(const modbus_cfg_t *cfg)
{
  app_identity_note_config(cfg ? cfg->device_id : NULL);
  points_engine_apply_config(cfg);
}

void points_profile_init(mbm_t *mbm)
{
  points_engine_init(mbm);
}

void points_profile_set_flash(W25Q_Handle *flash)
{
  points_engine_set_flash(flash);
}

void points_profile_sample_due(void)
{
  points_engine_sample_due();
}

void points_profile_flush_events(void)
{
  points_engine_flush_events();
}

void points_profile_di_edge_isr(uint16_t gpio_pin)
{
  points_engine_di_edge_isr(gpio_pin);
}

const char *app_profile_build_telemetry(void)
{
  return points_engine_build_telemetry();
}

uint8_t app_profile_pop_event(char *payload, size_t payload_size)
{
  return points_engine_pop_event(payload, payload_size);
}

void app_profile_unpop_event(void)
{
  points_engine_unpop_event();
}

const char *app_profile_device_id(void)
{
  return points_engine_get_device_id();
}

const char *app_profile_config_id(void)
{
  return points_engine_get_config_id();
}

const char *app_profile_api_key(void)
{
  return points_engine_get_api_key();
}

uint8_t app_profile_has_valid_config(void)
{
  return points_engine_has_valid_config();
}

uint32_t app_profile_telemetry_interval_ms(void)
{
  return points_engine_get_telemetry_interval_ms();
}

const char *app_profile_config_hash(void)
{
  return points_engine_get_config_hash();
}

const char *app_profile_last_telemetry(uint32_t *seq)
{
  return points_engine_last_telemetry(seq);
}

uint32_t app_profile_events_dropped(void)
{
  return points_engine_events_dropped();
}

void app_profile_service(void)
{
  points_engine_seq_service();
}

uint16_t app_profile_relay_flags(void)
{
  return points_engine_relay_flags();
}

uint8_t app_profile_reported_relays(uint8_t *mask)
{
  return points_engine_reported_relays(mask);
}

uint8_t app_profile_relay_command_allowed(const char *port_key, uint8_t requested)
{
  return points_engine_relay_command_allowed(port_key, requested);
}

uint8_t app_profile_write_submit(const char *act_id, const char *write_id, double value, const char **reason)
{
  return points_engine_modbus_write_submit(act_id, write_id, value, reason);
}

uint8_t app_profile_write_take_result(char *act_id, size_t id_size, const char **status, const char **reason,
                                      char *readback, size_t rb_size)
{
  return points_engine_modbus_write_take_result(act_id, id_size, status, reason, readback, rb_size);
}

/* Parse, save, read back: the copy that runs is always the one read back from flash. */
app_profile_store_result_t app_profile_store_config(cJSON *config, const char *hash, const char *config_id,
                                                    const char **reason)
{
  modbus_cfg_t *work_cfg = modbus_cfg_workspace();
  memset(work_cfg, 0, sizeof(*work_cfg));
  if (reason) *reason = NULL;

  if (!modbus_cfg_from_cjson(config, work_cfg)) {
    if (reason) *reason = modbus_cfg_parse_error();
    return APP_PROFILE_STORE_PARSE_FAILED;
  }

  strncpy(work_cfg->hash, hash ? hash : "", sizeof(work_cfg->hash) - 1U);
  work_cfg->hash[sizeof(work_cfg->hash) - 1U] = '\0';

  print("[CONFIG] parsed telemetryInterval=%lu ms sampleInterval=%lu ms points=%u\r\n",
        (unsigned long)work_cfg->telemetry_interval_ms,
        (unsigned long)work_cfg->sample_interval_ms,
        work_cfg->point_count);

  if (!modbus_cfg_save(work_cfg)) return APP_PROFILE_STORE_SAVE_FAILED;

  memset(work_cfg, 0, sizeof(*work_cfg));
  if (!modbus_cfg_load(work_cfg)) return APP_PROFILE_STORE_RELOAD_FAILED;
  if (strcmp(work_cfg->config_id, config_id ? config_id : "") != 0) return APP_PROFILE_STORE_VERIFY_FAILED;
  return APP_PROFILE_STORE_OK;
}

void app_profile_activate_stored_config(void)
{
  modbus_cfg_t *work_cfg = modbus_cfg_workspace();
  points_profile_set_cfg(work_cfg);
  debug_uart_set_enabled(modbus_cfg_debug_print_enabled(work_cfg));
}
