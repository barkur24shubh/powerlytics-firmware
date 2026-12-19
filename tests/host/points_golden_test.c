/* Golden test of the points profile: configuration parsing, the stored configuration, telemetry, events, rules,
 * relay holds and Modbus reads and writes, run on a PC against fake hardware (tests/host/fakes).
 *
 * It prints everything a device would send or store; tests/host/run.sh compares that with
 * tests/host/golden/points_profile.txt. The golden file was made from firmware 1.0.29 before the phase 2
 * restructure. A difference means bytes a unit sends or stores have changed: treat it as a device contract
 * change, never just regenerate the file.
 *
 *   points_golden_test <fixture.json>...
 */
#include "points_profile.h"
#include "modbus_config.h"
#include "modbus_config_json.h"
#include "points_fakes.h"
#include "cJSON.h"
#include "debug_uart.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t fnv1a(const void *data, size_t len)
{
  const uint8_t *p = (const uint8_t *)data;
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < len; i++) { h ^= p[i]; h *= 16777619u; }
  return h;
}

static char *read_file(const char *path)
{
  FILE *f = fopen(path, "rb");
  if (!f) return NULL;
  fseek(f, 0, SEEK_END);
  long n = ftell(f);
  fseek(f, 0, SEEK_SET);
  char *buf = calloc(1, (size_t)n + 1U);
  if (buf && fread(buf, 1, (size_t)n, f) != (size_t)n) { free(buf); buf = NULL; }
  fclose(f);
  return buf;
}

static void dump_cfg(const modbus_cfg_t *c)
{
  printf("  cfg bytes=%zu fnv=%08x device=%s config=%s imei=%s deployment=%s\n", sizeof(*c),
         fnv1a(c, sizeof(*c)), c->device_id, c->config_id, c->imei, c->deployment_id);
  printf("  cfg telemetry=%lu sample=%lu full=%u cap=%u proto=%u flags=0x%04x header=%u debug=0x%02x\n",
         (unsigned long)c->telemetry_interval_ms, (unsigned long)c->sample_interval_ms, c->send_full_snapshot,
         c->event_cap_per_interval, c->protocol_version, c->reserved_flags, c->reserved_header, c->debug_flags);
  for (uint8_t i = 0; i < c->point_count; i++) {
    const powerlytics_point_cfg_t *p = &c->points[i];
    printf("  point %s kind=%u en=%u edge=%u ah=%u width=%u union=%u deb=%lu roll=%lu scale=%g off=%g unit=%s rules=%u",
           p->key, p->kind, p->enabled, p->edge, p->active_high, p->counter_width, p->filter_ns,
           (unsigned long)p->debounce_ms, (unsigned long)p->rollover_at, (double)p->scale, (double)p->offset, p->unit,
           p->rule_count);
    for (uint8_t r = 0; r < p->rule_count; r++) {
      const powerlytics_rule_cfg_t *rl = &p->rules[r];
      printf(" [t=%u en=%u sev=%u latch=%u dur=%lu rec=%lu hi=%g lo=%g hy=%g ctx=%u act=0x%02x]", rl->type, rl->enabled,
             rl->severity, rl->latch_mode, (unsigned long)rl->duration_ms, (unsigned long)rl->recovery_duration_ms,
             (double)rl->high, (double)rl->low, (double)rl->hysteresis, rl->context_count, rl->act);
    }
    printf("\n");
  }
  for (uint8_t s = 0; s < c->slave_count; s++) {
    const mb_slave_cfg_t *sl = &c->slaves[s];
    printf("  slave %s id=%u baud=%lu %u/%u/%u every=%lu timeout=%lu retries=%u reads=%u writes=%u\n", sl->unique_slave_id,
           sl->slave_id, (unsigned long)sl->baud, sl->data_bits, sl->parity, sl->stop_bits, (unsigned long)sl->interval_ms,
           (unsigned long)sl->timeout_ms, sl->retries, sl->read_count, c->write_count[s]);
  }
}

static void drain_events(void)
{
  char ev[600];
  while (app_profile_pop_event(ev, sizeof(ev))) printf("  EVENT %s\n", ev);
}

/* Runs the unit for `ms` milliseconds in 10 ms steps, the way the Modbus task and the runtime loop call the engine. */
static void run_for(uint32_t ms, uint32_t *next_telemetry)
{
  for (uint32_t t = 0; t < ms; t += 10U) {
    host_tick += 10U;
    points_profile_sample_due();
    app_profile_service();
    if ((int32_t)(host_tick - *next_telemetry) >= 0) {
      *next_telemetry = host_tick + app_profile_telemetry_interval_ms();
      printf("  t=%lu TELEMETRY %s\n", (unsigned long)host_tick, app_profile_build_telemetry());
      drain_events();
    }
  }
}

static void di_edge(uint8_t index, uint8_t level)
{
  host_di[index] = level;
  points_profile_di_edge_isr((uint16_t)(1U << index));
}

static void scenario(const char *name)
{
  static mbm_t mbm;
  uint32_t next_telemetry = host_tick + 1000U;

  static W25Q_Handle flash;
  host_reset_flash();
  modbus_cfg_set_flash(&flash);
  points_profile_set_flash(&flash);
  modbus_cfg_t *work = modbus_cfg_workspace();

  /* The stored configuration: save, then load it back as a reboot does. */
  modbus_cfg_t parsed = *work;
  if (!modbus_cfg_save(&parsed)) { printf("  save FAILED\n"); return; }
  printf("  flash slotA fnv=%08x slotB fnv=%08x\n", fnv1a(&host_flash[0x060000], 0x4000), fnv1a(&host_flash[0x064000], 0x4000));
  static modbus_cfg_t loaded;
  if (!modbus_cfg_load(&loaded)) { printf("  load FAILED\n"); return; }
  printf("  load ok same=%s\n", memcmp(&loaded, work, sizeof(loaded)) == 0 ? "yes" : "no");
  if (!modbus_cfg_save(&loaded)) { printf("  save 2 FAILED\n"); return; }
  printf("  flash after 2nd save slotA fnv=%08x slotB fnv=%08x\n", fnv1a(&host_flash[0x060000], 0x4000),
         fnv1a(&host_flash[0x064000], 0x4000));

  memset(host_di, 0, sizeof(host_di));
  for (int i = 0; i < 10; i++) host_ai_mv[i] = 1000U + (uint32_t)i * 100U;
  points_profile_set_cfg(&loaded);
  points_profile_init(&mbm);
  printf("  valid=%u config=%s hash=%s interval=%lu relayflags=0x%04x\n", app_profile_has_valid_config(),
         app_profile_config_id(), app_profile_config_hash(),
         (unsigned long)app_profile_telemetry_interval_ms(), app_profile_relay_flags());

  run_for(600, &next_telemetry);
  di_edge(0, 1);                                   /* DI_1 rises */
  host_pulse_total[0] += 7; host_pulse_delta[0] += 7;
  host_pulse_total[1] += 2; host_pulse_delta[1] += 2;
  run_for(700, &next_telemetry);
  for (int i = 0; i < 10; i++) host_ai_mv[i] = 3500U + (uint32_t)i * 150U; /* crosses the high thresholds */
  run_for(900, &next_telemetry);
  di_edge(0, 0);                                   /* DI_1 falls */
  di_edge(2, 1);
  run_for(800, &next_telemetry);

  printf("  relay allowed RO_1 on=%u off=%u RO_2 on=%u off=%u RO_9=%u\n",
         app_profile_relay_command_allowed("RO_1", 1U), app_profile_relay_command_allowed("RO_1", 0U),
         app_profile_relay_command_allowed("RO_2", 1U), app_profile_relay_command_allowed("RO_2", 0U),
         app_profile_relay_command_allowed("RO_9", 1U));
  uint8_t mask = 0;
  /* Called before the printf: the order arguments are evaluated in is up to the compiler. */
  const uint8_t relays_valid = app_profile_reported_relays(&mask);
  printf("  reported relays valid=%u mask=0x%02x events_dropped=%lu\n", relays_valid, mask,
         (unsigned long)app_profile_events_dropped());

  const struct { const char *id; double v; } writes[] = {
    {"setpoint", 42.5}, {"setpoint", 1000.0}, {"setpoint", 3.3}, {"pump_coil", 1.0}, {"nope", 1.0},
  };
  for (size_t i = 0; i < sizeof(writes) / sizeof(writes[0]); i++) {
    const char *why = NULL;
    char act[24];
    snprintf(act, sizeof(act), "act-%zu", i);
    uint8_t ok = app_profile_write_submit(act, writes[i].id, writes[i].v, &why);
    printf("  write %s %g -> %s %s\n", writes[i].id, writes[i].v, ok ? "queued" : "refused", why ? why : "");
    if (!ok) continue;
    run_for(400, &next_telemetry);
    char rid[40], rb[40];
    const char *st = NULL, *rs = NULL;
    if (app_profile_write_take_result(rid, sizeof(rid), &st, &rs, rb, sizeof(rb)))
      printf("  write result %s %s %s %s\n", rid, st ? st : "", rs ? rs : "", rb);
    else
      printf("  write result none\n");
  }
  for (int i = 0; i < 10; i++) host_ai_mv[i] = 1000U; /* back to normal: recoveries */
  run_for(1500, &next_telemetry);
  uint32_t seq = 0;
  const char *last = app_profile_last_telemetry(&seq);
  printf("  last telemetry seq=%lu len=%zu\n", (unsigned long)seq, last ? strlen(last) : 0U);
  (void)name;
}

/* The configuration-receive sequence exactly as mqtt_handler.c ran it inline before phase 2 (firmware 1.0.29),
 * kept here to prove app_profile_store_config() + app_profile_activate_stored_config() do the same thing. */
static int legacy_store(cJSON *cfg, const char *hash, const char *id_str, const char **reason)
{
  modbus_cfg_t *work_cfg = modbus_cfg_workspace();
  memset(work_cfg, 0, sizeof(*work_cfg));
  if (!modbus_cfg_from_cjson(cfg, work_cfg)) { *reason = modbus_cfg_parse_error(); return 1; }
  strncpy(work_cfg->hash, hash, sizeof(work_cfg->hash) - 1U);
  work_cfg->hash[sizeof(work_cfg->hash) - 1U] = '\0';
  if (!modbus_cfg_save(work_cfg)) return 2;
  memset(work_cfg, 0, sizeof(*work_cfg));
  if (!modbus_cfg_load(work_cfg)) return 3;
  if (strcmp(work_cfg->config_id, id_str) != 0) return 4;
  points_profile_set_cfg(work_cfg);
  debug_uart_set_enabled(modbus_cfg_debug_print_enabled(work_cfg));
  return 0;
}

static void store_section(const char *path)
{
  static const char hash[] = "5f2b9c1d0e3a4b6c7d8e9f00112233445566778899aabbccddeeff0011223344";
  static uint8_t flash_legacy[0x8000];
  static modbus_cfg_t cfg_legacy;
  char *json = read_file(path);
  cJSON *root = json ? cJSON_Parse(json) : NULL;
  cJSON *idj = root ? cJSON_GetObjectItemCaseSensitive(root, "configId") : NULL;
  const char *id = cJSON_IsString(idj) ? idj->valuestring : "";
  const char *base = strrchr(path, '/');
  printf("== store %s\n", base ? base + 1 : path);
  if (!root) { printf("  not json\n"); free(json); return; }

  host_reset_flash();
  const char *why_legacy = NULL;
  int legacy = legacy_store(root, hash, id, &why_legacy);
  memcpy(flash_legacy, &host_flash[0x060000], sizeof(flash_legacy));
  cfg_legacy = *modbus_cfg_workspace();

  host_reset_flash();
  const char *why = NULL;
  app_profile_store_result_t r = app_profile_store_config(root, hash, id, &why);
  if (r == APP_PROFILE_STORE_OK) app_profile_activate_stored_config();
  printf("  result=%d reason=%s valid=%u config=%s hash=%s\n", (int)r, why ? why : "", app_profile_has_valid_config(),
         app_profile_config_id(), app_profile_config_hash());
  printf("  flash fnv=%08x same as legacy sequence: result=%s flash=%s workspace=%s\n", fnv1a(&host_flash[0x060000], 0x8000),
         ((int)r == legacy && ((why == NULL && why_legacy == NULL) || (why && why_legacy && strcmp(why, why_legacy) == 0))) ? "yes" : "NO",
         memcmp(flash_legacy, &host_flash[0x060000], sizeof(flash_legacy)) == 0 ? "yes" : "NO",
         memcmp(&cfg_legacy, modbus_cfg_workspace(), sizeof(cfg_legacy)) == 0 ? "yes" : "NO");
  cJSON_Delete(root);
  free(json);
}

int main(int argc, char **argv)
{
  host_out = stdout;
  host_reset_flash();
  memset(host_internal_cfg, 0xFF, sizeof(host_internal_cfg));
  for (int i = 1; i < argc; i++) {
    const char *base = strrchr(argv[i], '/');
    base = base ? base + 1 : argv[i];
    printf("== %s\n", base);
    char *json = read_file(argv[i]);
    if (!json) { printf("  unreadable\n"); return 2; }
    modbus_cfg_t *cfg = modbus_cfg_workspace();
    memset(cfg, 0, sizeof(*cfg));
    if (!modbus_cfg_from_json(json, cfg)) {
      printf("  parse error: %s\n", modbus_cfg_parse_error());
    } else {
      printf("  parse ok\n");
      dump_cfg(cfg);
      scenario(base);
    }
    free(json);
  }
  for (int i = 1; i < argc; i++) store_section(argv[i]);
  return 0;
}
