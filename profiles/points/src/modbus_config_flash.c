#include "modbus_config.h"
#include "stm32f4xx_hal.h"
#include "app_config_store.h"
#include "debug_uart.h"
#include <stddef.h>
#include <string.h>

/*
 * Where the configuration lives (2026-11-17):
 *
 * Two copies (A/B) in the external W25Q, each 16 KB (4 x 4 KB sectors):
 *   A = 0x060000, B = 0x064000 (free space between the engine sequence
 *   sector at 0x050000 and the OTA backup slot at 0x080000).
 * A save goes to the copy that is NOT the newest valid one: erase, write
 * the body, verify, and only then write the small header (magic, sequence,
 * length, crc). Power lost at any point leaves the previous copy valid.
 * Load takes the valid copy with the highest sequence.
 *
 * Before, the config was one internal-flash sector (sector 7, 0x08060000)
 * erased and rewritten in place: a power cut between erase and write left
 * no config at all, the 128 KB erase stalled the CPU for ~1-2 s, and an OTA
 * rollback (which restores the whole application region) also restored an
 * old config. That sector is now only read once, to migrate older units.
 *
 * The A/B slot mechanics are the shared platform store (platform/core: app_config_store); this file says
 * where the slots are and what a valid body is. The bytes on flash are unchanged.
 */
#define CFG_SLOT_A_ADDR        0x060000UL
#define CFG_SLOT_B_ADDR        0x064000UL
#define CFG_SLOT_SPAN          0x004000UL
#define CFG_SLOT_MAGIC         0x53474643UL /* "CFGS" */

static void *s_cfg_flash;

void modbus_cfg_set_flash(void *flash)
{
  s_cfg_flash = flash;
}

/* ---- Choose Flash location (edit if your flash size differs) ---- */
#ifndef MODBUS_CFG_FLASH_ADDR
#define MODBUS_CFG_FLASH_ADDR   (0x08060000u)      // adjust to your MCU flash map
#endif

#ifndef MODBUS_CFG_FLASH_SECTOR
#define MODBUS_CFG_FLASH_SECTOR FLASH_SECTOR_7
#endif


_Static_assert(APP_CONFIG_STORE_HDR_SIZE + sizeof(modbus_cfg_t) <= CFG_SLOT_SPAN, "config does not fit one W25Q slot");

static modbus_cfg_t s_cfg_workspace;

modbus_cfg_t *modbus_cfg_workspace(void)
{
  return &s_cfg_workspace;
}

static uint32_t cfg_crc32_calc(const modbus_cfg_t *cfg)
{
  static const uint8_t zero_crc[sizeof(uint32_t)] = {0U, 0U, 0U, 0U};
  const uint8_t *bytes = (const uint8_t*)cfg;
  uint32_t crc = 0xFFFFFFFFu;
  const uint32_t crc_off = (uint32_t)offsetof(modbus_cfg_t, crc32);

  crc = app_crc32_update(crc, bytes, crc_off);
  crc = app_crc32_update(crc, zero_crc, sizeof(zero_crc));
  crc = app_crc32_update(crc, bytes + crc_off + sizeof(uint32_t),
                     cfg->length - crc_off - (uint32_t)sizeof(uint32_t));
  return ~crc;
}

/* ---------- Defaults ---------- */
//void modbus_cfg_defaults(modbus_cfg_t *cfg)
//{
//  if (!cfg) return;
//  memset(cfg, 0, sizeof(*cfg));
//
//  cfg->magic   = MODBUS_CFG_MAGIC;
//  cfg->version = MODBUS_CFG_VERSION;
//  cfg->length  = sizeof(modbus_cfg_t);
//
//  // identifiers empty by default
//  cfg->device_id[0] = '\0';
//  cfg->config_id[0] = '\0';
//  cfg->imei[0]      = '\0';
//
//  // no slaves by default
//  cfg->slave_count = 0;
//
//  // (optional) you can preset per-slave defaults here, but not required
//}
void modbus_cfg_defaults(modbus_cfg_t *cfg)
{
  if (!cfg) return;
  memset(cfg, 0, sizeof(*cfg));

  cfg->magic   = MODBUS_CFG_MAGIC;
  cfg->version = MODBUS_CFG_VERSION;
  cfg->length  = sizeof(modbus_cfg_t);

  // identifiers empty by default
  cfg->device_id[0] = '\0';
  cfg->config_id[0] = '\0';
  cfg->imei[0]      = '\0';

  // new fields
  cfg->deployment_id[0] = '\0';
  cfg->hash[0]          = '\0';
  cfg->api_key[0]       = '\0';
  cfg->protocol_version = 1U;
  cfg->send_full_snapshot = 1U;
  cfg->event_cap_per_interval = POWERLYTICS_DEFAULT_EVENT_CAP;
  cfg->point_count = 0U;
  cfg->telemetry_interval_ms = MODBUS_DEFAULT_TELEMETRY_INTERVAL_MS;
  cfg->sample_interval_ms = POWERLYTICS_DEFAULT_SAMPLE_INTERVAL_MS;
  modbus_cfg_set_debug_print_enabled(cfg,
                                     modbus_cfg_default_debug_print_enabled());

  // no slaves by default
  cfg->slave_count = 0;
}

static uint32_t clamp_telemetry_interval_ms(uint32_t value)
{
  if (value < MODBUS_MIN_TELEMETRY_INTERVAL_MS) {
    return MODBUS_DEFAULT_TELEMETRY_INTERVAL_MS;
  }

  if (value > MODBUS_MAX_TELEMETRY_INTERVAL_MS) {
    return MODBUS_MAX_TELEMETRY_INTERVAL_MS;
  }

  return value;
}

static uint32_t clamp_sample_interval_ms(uint32_t value)
{
  if (value < POWERLYTICS_MIN_SAMPLE_INTERVAL_MS) {
    return POWERLYTICS_DEFAULT_SAMPLE_INTERVAL_MS;
  }

  if (value > POWERLYTICS_MAX_SAMPLE_INTERVAL_MS) {
    return POWERLYTICS_MAX_SAMPLE_INTERVAL_MS;
  }

  return value;
}

/* ---------- Validate flash struct ---------- */
static bool cfg_is_valid(const modbus_cfg_t *cfg)
{
  if (cfg->magic != MODBUS_CFG_MAGIC) return false;
  /* Version 5 is the current image; a version 4 image (before write points) is its prefix and still loads. */
  if (!((cfg->version == MODBUS_CFG_VERSION && cfg->length == sizeof(modbus_cfg_t)) ||
        (MODBUS_CFG_V4_LENGTH != 0u && cfg->version == MODBUS_CFG_VERSION_PREV && cfg->length == MODBUS_CFG_V4_LENGTH))) return false;

  if (cfg->slave_count > MODBUS_MAX_SLAVES) return false;
  if (cfg->point_count > POWERLYTICS_MAX_POINTS) return false;

  // validate read counts (defensive)
  for (uint8_t i = 0; i < cfg->slave_count; i++) {
    if (cfg->slaves[i].read_count > MODBUS_MAX_READS_PER_SLAVE) return false;
  }

  uint32_t calc = cfg_crc32_calc(cfg);
  return (cfg->crc32 == calc);
}

/* ---------- Load ---------- */
static void cfg_normalise(modbus_cfg_t *out)
{
  out->telemetry_interval_ms = clamp_telemetry_interval_ms(out->telemetry_interval_ms);
  out->sample_interval_ms = clamp_sample_interval_ms(out->sample_interval_ms);
  if (out->event_cap_per_interval == 0U) {
    out->event_cap_per_interval = POWERLYTICS_DEFAULT_EVENT_CAP;
  }
}

static uint8_t cfg_length_ok(uint32_t length)
{
  return (length == sizeof(modbus_cfg_t) || (MODBUS_CFG_V4_LENGTH != 0u && length == MODBUS_CFG_V4_LENGTH)) ? 1U : 0U;
}

/* The body is the current size, or the version 4 size (the write points then read as zero). */
static uint8_t cfg_body_ok(void *body, uint32_t length)
{
  modbus_cfg_t *out = (modbus_cfg_t *)body;
  (void)length;
  if (!cfg_is_valid(out)) return 0U;
  if (out->version != MODBUS_CFG_VERSION) {
    /* Upgraded in memory; the next save writes it as version 5. */
    out->version = MODBUS_CFG_VERSION;
    out->length = sizeof(modbus_cfg_t);
  }
  return 1U;
}

static const app_config_store_t s_cfg_store = {
  .magic = CFG_SLOT_MAGIC,
  .slot_a = CFG_SLOT_A_ADDR,
  .slot_b = CFG_SLOT_B_ADDR,
  .span = CFG_SLOT_SPAN,
  .body_size = sizeof(modbus_cfg_t),
  .length_ok = cfg_length_ok,
  .body_ok = cfg_body_ok,
  .log_tag = "[CONFIG][FLASH]",
};

bool modbus_cfg_load(modbus_cfg_t *out)
{
  if (!out) return false;

  if (app_config_store_load(&s_cfg_store, s_cfg_flash, out)) {
    cfg_normalise(out);
    return true;
  }

  /* Units configured before 2026-11-17 keep their config in internal flash:
   * use it once and copy it into the W25Q slots. */
  const modbus_cfg_t *in_flash = (const modbus_cfg_t*)MODBUS_CFG_FLASH_ADDR;
  if (cfg_is_valid(in_flash)) {
    memcpy(out, in_flash, sizeof(*out));
    if (s_cfg_flash) {
      print("[CONFIG][FLASH] migrating config from internal flash to W25Q\r\n");
      (void)modbus_cfg_save(out);
      memcpy(out, in_flash, sizeof(*out));
    }
    cfg_normalise(out);
    return true;
  }

  modbus_cfg_defaults(out);
  return false;
}

/* ---------- Save ---------- */
bool modbus_cfg_save(const modbus_cfg_t *cfg)
{
  if (!cfg || !s_cfg_flash) return false;

  modbus_cfg_t *w = &s_cfg_workspace;
  if (cfg != w) {
    memcpy(w, cfg, sizeof(*w));
  }

  // enforce header fields
  w->magic   = MODBUS_CFG_MAGIC;
  w->version = MODBUS_CFG_VERSION;
  w->length  = sizeof(modbus_cfg_t);

  // clamp counts (defensive; the JSON parser already refuses over-limit configs)
  if (w->slave_count > MODBUS_MAX_SLAVES) w->slave_count = MODBUS_MAX_SLAVES;
  if (w->point_count > POWERLYTICS_MAX_POINTS) w->point_count = POWERLYTICS_MAX_POINTS;
  w->telemetry_interval_ms = clamp_telemetry_interval_ms(w->telemetry_interval_ms);
  w->sample_interval_ms = clamp_sample_interval_ms(w->sample_interval_ms);
  if (w->protocol_version == 0U) w->protocol_version = 1U;
  if (w->event_cap_per_interval == 0U) w->event_cap_per_interval = POWERLYTICS_DEFAULT_EVENT_CAP;
  for (uint8_t i = 0; i < w->slave_count; i++) {
    if (w->slaves[i].read_count > MODBUS_MAX_READS_PER_SLAVE) {
      w->slaves[i].read_count = MODBUS_MAX_READS_PER_SLAVE;
    }
  }
  w->crc32 = cfg_crc32_calc(w);

  return app_config_store_save(&s_cfg_store, s_cfg_flash, w, sizeof(*w)) ? true : false;
}
