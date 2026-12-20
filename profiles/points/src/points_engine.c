#include "points_engine.h"
#include "mb_plan.h"
#include "app_mem.h"
#include "app_rule_eval.h"
#include "app_rule_action.h"

#include "app_board_io.h"
#include "app_pulse.h"
#include "app_debug_led.h"
#include "app_log.h"
#include "app_watchdog.h"
#include "board_profile.h"
#include "debug_uart.h"
#include "rtc_manager.h"

#include "cmsis_os.h"
#include "app_board.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#ifndef ENGINE_JSON_MAX   /* telemetry buffer; a variant may size it (FW_APP_DEFINES) */
#define ENGINE_JSON_MAX        8192U
#endif
#define ENGINE_EVENT_MAX       512U
/* Events waiting to be published. Each takes one publish (seconds on the modem), so a burst of edges from several inputs
 * outlasts a queue of 8 (bench test 2026-12-17: 80 edges in 16 s lost most of them and delivered the rest up to 60 s late). */
#ifndef ENGINE_EVENT_SLOTS   /* a variant may size it (FW_APP_DEFINES) */
#define ENGINE_EVENT_SLOTS     12U
#endif
#define ENGINE_EVENT_QUEUE     (ENGINE_EVENT_SLOTS + 1U)
#define ENGINE_MB_REG_MAX      125U
#define ENGINE_SEQ_W25Q_ADDR   0x050000UL
#define ENGINE_SEQ_MAGIC       0x50515331UL /* PQS1 */
#define ENGINE_SEQ_SLOT_SIZE   16U
#define ENGINE_SEQ_SLOT_COUNT  (W25Q_SECTOR_SIZE / ENGINE_SEQ_SLOT_SIZE)
#define ENGINE_MODBUS_DEFAULT_INTERVAL_MS 1000UL
#define ENGINE_MODBUS_DEFAULT_TIMEOUT_MS  2000UL
#define ENGINE_DI_DEBOUNCE_MS              POWERLYTICS_DEFAULT_DI_DEBOUNCE_MS

#ifndef BOARD_DI_COUNT
#define BOARD_DI_COUNT 8U
#endif

#ifndef BOARD_AI_COUNT
#define BOARD_AI_COUNT 10U
#endif

#ifndef BOARD_RELAY_COUNT
#define BOARD_RELAY_COUNT 5U
#endif

#define ENGINE_MAX_DI_CHANNELS 8U
#define ENGINE_MAX_AI_CHANNELS 10U
#ifndef FW_FEATURE_IO_POINTS
#define FW_FEATURE_IO_POINTS 1
#endif
#if FW_FEATURE_IO_POINTS
#define ENGINE_DI_CHANNELS ((BOARD_DI_COUNT < ENGINE_MAX_DI_CHANNELS) ? BOARD_DI_COUNT : ENGINE_MAX_DI_CHANNELS)
#define ENGINE_AI_CHANNELS ((BOARD_AI_COUNT < ENGINE_MAX_AI_CHANNELS) ? BOARD_AI_COUNT : ENGINE_MAX_AI_CHANNELS)
#define ENGINE_RELAY_CHANNELS BOARD_RELAY_COUNT
#else
/* Modbus-only variant: no analog, digital or relay point is sampled, raised or reported. */
#define ENGINE_DI_CHANNELS 0U
#define ENGINE_AI_CHANNELS 0U
#define ENGINE_RELAY_CHANNELS 0U
#endif

/* Analog alarm state machine lives in app_rule_eval.c (host-tested). */
typedef app_rule_runtime_t rule_runtime_t;

typedef struct {
  uint8_t present;
  uint8_t last;
  uint8_t seeded;
  uint32_t last_edge_ms;
  uint32_t transitions;
  uint32_t on_duration_ms;
  rule_runtime_t rules[POWERLYTICS_MAX_RULES_PER_POINT];
} digital_runtime_t;

typedef struct {
  uint8_t present;
  uint8_t seeded;
  float last;
  float min;
  float max;
  double sum;
  uint32_t samples;
  char min_ts[40];
  char max_ts[40];
  rule_runtime_t rules[POWERLYTICS_MAX_RULES_PER_POINT];
} analog_runtime_t;

typedef struct {
  uint8_t present;
  uint8_t seeded;
  uint8_t retry_attempt;
  float last;
  float previous;
  uint32_t transitions;
  uint32_t on_duration_ms;
  uint32_t last_edge_ms;
  uint32_t counter_baseline;
  uint32_t counter_last;
  uint32_t counter_delta;
  uint32_t raw_last;
  analog_runtime_t analog;
  rule_runtime_t rules[POWERLYTICS_MAX_RULES_PER_POINT];
} modbus_read_runtime_t;

typedef struct {
  uint32_t magic;
  uint32_t telemetry_seq;
  uint32_t event_seq;
  uint32_t crc32;
} seq_record_t;

extern char app_boot_id[48];
static uint32_t s_last_built_seq;
static uint8_t  s_last_built_valid;
static modbus_cfg_t s_cfg;
/* Relay states as last put into a telemetry snapshot (bit i = RO_(i+1) ON). */
static uint8_t s_reported_relays;
static uint8_t s_reported_relays_valid;
static uint8_t s_cfg_valid;
static mbm_t *s_mbm;
static W25Q_Handle *s_flash;
static uint32_t s_next_sample_ms;
static uint32_t s_next_telemetry_seq = 1U;
static uint32_t s_next_event_seq = 1U;
/* Event seq last written to flash, and events dropped because the queue was
 * full (2026-11-18). */
static uint32_t s_saved_event_seq;
static uint32_t s_saved_seq_tick;
static volatile uint32_t s_events_dropped;
static uint8_t s_events_this_interval;

static digital_runtime_t s_di[8];
static analog_runtime_t s_ai[10];
static modbus_read_runtime_t s_mi[MODBUS_MAX_SLAVES][MODBUS_MAX_READS_PER_SLAVE];
static uint32_t s_modbus_next_poll[MODBUS_MAX_SLAVES];
/* Index of the next request group to poll for each slave (groups are planned from the reads by mb_plan_groups). */
static uint8_t s_modbus_next_read[MODBUS_MAX_SLAVES];
static mb_group_t s_mb_groups[MODBUS_MAX_SLAVES][MODBUS_MAX_READS_PER_SLAVE] APP_CCMRAM;
static uint8_t s_mb_order[MODBUS_MAX_SLAVES][MODBUS_MAX_READS_PER_SLAVE] APP_CCMRAM;
/* Reads a meter refused as part of a group (Modbus exception): polled on their own until the next configuration. */
static uint8_t s_mb_solo[MODBUS_MAX_SLAVES][MODBUS_MAX_READS_PER_SLAVE] APP_CCMRAM;
static uint8_t s_mb_group_count[MODBUS_MAX_SLAVES];

/* CPU-only JSON storage lives in CCM so normal SRAM remains available to DMA and FreeRTOS. */
static char s_telemetry_json[ENGINE_JSON_MAX] APP_CCMRAM;
static char s_event_queue[ENGINE_EVENT_QUEUE][ENGINE_EVENT_MAX] APP_CCMRAM;

/* Relays held by a rule's local action (FH-018, 1.0.19). */
static app_act_t s_act;
static volatile uint8_t s_event_w;
static volatile uint8_t s_event_r;
static uint16_t s_mb_regs[ENGINE_MB_REG_MAX];
static volatile uint8_t s_di_event_pending[8][POWERLYTICS_MAX_RULES_PER_POINT];
static volatile uint8_t s_di_event_previous[8][POWERLYTICS_MAX_RULES_PER_POINT];
static volatile uint8_t s_di_event_current[8][POWERLYTICS_MAX_RULES_PER_POINT];
/* Edge rule chatter filter: rule debounceMs is the minimum time between two
 * events of the same rule; edges inside it are counted and the count goes
 * out with the next event as data.suppressed. */
static uint32_t s_di_rule_last_ms[8][POWERLYTICS_MAX_RULES_PER_POINT];
static uint8_t  s_di_rule_sent[8][POWERLYTICS_MAX_RULES_PER_POINT];
static uint32_t s_di_rule_suppressed[8][POWERLYTICS_MAX_RULES_PER_POINT];
static volatile uint16_t s_di_irq_pending_mask;
static volatile uint32_t s_di_irq_tick[ENGINE_MAX_DI_CHANNELS];

static void service_pending_di_edges(void);

static int jb_append(char *dst, int max, int *idx, const char *fmt, ...)
{
  if (!dst || !idx || *idx >= max) return -1;

  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(&dst[*idx], (size_t)(max - *idx), fmt, ap);
  va_end(ap);

  if (n < 0) return -1;
  if (n >= (max - *idx)) {
    *idx = max;
    return -1;
  }

  *idx += n;
  return 0;
}

static uint32_t crc32_sw(const void *data, uint32_t len)
{
  const uint8_t *p = (const uint8_t *)data;
  uint32_t crc = 0xFFFFFFFFUL;

  for (uint32_t i = 0U; i < len; i++) {
    crc ^= p[i];
    for (uint8_t b = 0U; b < 8U; b++) {
      uint32_t mask = (uint32_t)(-(int32_t)(crc & 1UL));
      crc = (crc >> 1) ^ (0xEDB88320UL & mask);
    }
  }

  return ~crc;
}

static uint8_t seq_record_valid(const seq_record_t *r)
{
  if (!r || r->magic != ENGINE_SEQ_MAGIC) return 0U;
  seq_record_t tmp = *r;
  uint32_t stored = tmp.crc32;
  tmp.crc32 = 0U;
  return (crc32_sw(&tmp, sizeof(tmp)) == stored) ? 1U : 0U;
}

/* Seq records ring over ENGINE_SEQ_SECTORS 4 KB sectors (0x050000-0x05FFFF,
 * free until 2026-11-19). Before, one sector took a 16-byte record every
 * telemetry and was erased every 256 saves: ~4 years of W25Q endurance at a
 * 5 s interval, ~1 year at 1 s. Sixteen sectors give 16x that; the next free
 * slot is kept in RAM instead of scanning up to 256 slots on every save. */
#define ENGINE_SEQ_SECTORS      16U
#define ENGINE_SEQ_TOTAL_SLOTS  (ENGINE_SEQ_SLOT_COUNT * ENGINE_SEQ_SECTORS)
static uint16_t s_seq_next_slot;

static uint32_t seq_slot_addr(uint16_t slot)
{
  return ENGINE_SEQ_W25Q_ADDR + ((uint32_t)slot * ENGINE_SEQ_SLOT_SIZE);
}

static void seq_store(void)
{
  if (!s_flash) return;

  seq_record_t rec;
  memset(&rec, 0, sizeof(rec));
  rec.magic = ENGINE_SEQ_MAGIC;
  rec.telemetry_seq = s_next_telemetry_seq;
  rec.event_seq = s_next_event_seq;
  rec.crc32 = crc32_sw(&rec, sizeof(rec));
  s_saved_event_seq = rec.event_seq;
  s_saved_seq_tick = HAL_GetTick();

  uint16_t slot = (uint16_t)(s_seq_next_slot % ENGINE_SEQ_TOTAL_SLOTS);
  uint32_t probe = 0U;
  if (!w25q_read(s_flash, seq_slot_addr(slot), (uint8_t *)&probe, sizeof(probe))) return;
  if (probe != 0xFFFFFFFFUL) {
    /* Entering a used sector (the oldest records): erase it first. */
    uint16_t first = (uint16_t)(slot - (slot % ENGINE_SEQ_SLOT_COUNT));
    if (!w25q_erase_sector_4k(s_flash, seq_slot_addr(first))) return;
  }
  if (w25q_write(s_flash, seq_slot_addr(slot), (const uint8_t *)&rec, sizeof(rec))) {
    s_seq_next_slot = (uint16_t)((slot + 1U) % ENGINE_SEQ_TOTAL_SLOTS);
  }
}

static void seq_load(void)
{
  if (!s_flash) return;

  seq_record_t rec;
  uint8_t found = 0U;
  uint16_t newest = 0U;
  uint32_t best_t = 0U, best_e = 0U;

  for (uint16_t slot = 0U; slot < ENGINE_SEQ_TOTAL_SLOTS; slot++) {
    if ((slot & 31U) == 0U) app_watchdog_force_refresh();
    memset(&rec, 0, sizeof(rec));
    if (!w25q_read(s_flash, seq_slot_addr(slot), (uint8_t *)&rec, sizeof(rec))) return;
    if (rec.magic == 0xFFFFFFFFUL) continue;
    if (!seq_record_valid(&rec)) continue;
    if (!found || rec.telemetry_seq > best_t || (rec.telemetry_seq == best_t && rec.event_seq >= best_e)) {
      best_t = rec.telemetry_seq;
      best_e = rec.event_seq;
      newest = slot;
      found = 1U;
    }
  }
  if (found) {
    s_next_telemetry_seq = best_t ? best_t : 1U;
    s_next_event_seq = best_e ? best_e : 1U;
    s_seq_next_slot = (uint16_t)((newest + 1U) % ENGINE_SEQ_TOTAL_SLOTS);
  } else {
    s_seq_next_slot = 0U;
  }

  /* Event seq is saved within ~1 s of each event (points_engine_seq_service),
   * so skip ahead at boot: an event raised after the last save would otherwise
   * reuse an eventId, and the platform drops a repeated eventId as a duplicate. */
  if (found) s_next_event_seq += 64U;
  seq_store();
}

void points_engine_seq_service(void)
{
  if (s_next_event_seq != s_saved_event_seq && (HAL_GetTick() - s_saved_seq_tick) >= 1000U) {
    seq_store();
  }
}

uint32_t points_engine_events_dropped(void)
{
  return s_events_dropped;
}

static uint32_t critical_enter(void)
{
  uint32_t primask = __get_PRIMASK();
  __disable_irq();
  return primask;
}

static void critical_exit(uint32_t primask)
{
  if (!primask) __enable_irq();
}

static uint8_t cfg_string_valid(const char *s)
{
  if (!s || s[0] == '\0') return 0U;
  if (strcmp(s, "unknown_device") == 0 || strcmp(s, "unknown_config") == 0 || strcmp(s, "missing") == 0) return 0U;
  return 1U;
}

static const powerlytics_point_cfg_t *find_point_any(const char *key)
{
  if (!key || !s_cfg_valid) return NULL;

  for (uint8_t i = 0U; i < s_cfg.point_count; i++) {
    if (strcmp(s_cfg.points[i].key, key) == 0) return &s_cfg.points[i];
  }

  return NULL;
}

static const powerlytics_point_cfg_t *find_channel_point_any(const char *prefix,
                                                             int index)
{
  char key[16];
  const powerlytics_point_cfg_t *p;

  if (!prefix) return NULL;

  snprintf(key, sizeof(key), "%s%d", prefix, index + 1);
  p = find_point_any(key);
  if (p) return p;

  if (strcmp(prefix, "DI_") == 0) {
    snprintf(key, sizeof(key), "DI%d", index + 1);
    p = find_point_any(key);
    if (p) return p;

    snprintf(key, sizeof(key), "di%d", index + 1);
    p = find_point_any(key);
    if (p) return p;

    snprintf(key, sizeof(key), "di_%d", index + 1);
    p = find_point_any(key);
    if (p) return p;
  } else if (strcmp(prefix, "AI_") == 0) {
    snprintf(key, sizeof(key), "AI%d", index + 1);
    p = find_point_any(key);
    if (p) return p;

    snprintf(key, sizeof(key), "ai%d", index + 1);
    p = find_point_any(key);
    if (p) return p;

    snprintf(key, sizeof(key), "ai_%d", index + 1);
    p = find_point_any(key);
    if (p) return p;
  }

  return NULL;
}

static void make_default_point(powerlytics_point_cfg_t *p, const char *prefix, int index, uint8_t kind)
{
  if (!p) return;
  memset(p, 0, sizeof(*p));
  snprintf(p->key, sizeof(p->key), "%s%d", prefix, index + 1);
  snprintf(p->name, sizeof(p->name), "%s%d", prefix, index + 1);
  p->kind = kind;
  p->enabled = 1U;
  p->edge = POWERLYTICS_EDGE_BOTH;
  p->active_high = 1U;
  p->scale = 1.0f;
  p->offset = 0.0f;
  p->counter_width = 32U;
  p->rollover_at = 0xFFFFFFFFUL;
  p->debounce_ms = ENGINE_DI_DEBOUNCE_MS;
}

static const powerlytics_point_cfg_t *point_or_default(const char *prefix,
                                                       int index,
                                                       uint8_t kind,
                                                       powerlytics_point_cfg_t *tmp)
{
  const powerlytics_point_cfg_t *p = find_channel_point_any(prefix, index);
  if (p) {
    if (!p->enabled || p->kind != kind) return NULL;
    return p;
  }

  make_default_point(tmp, prefix, index, kind);
  return tmp;
}

static uint8_t di_event_rule_count(const powerlytics_point_cfg_t *p)
{
  if (!p || p->kind != POWERLYTICS_POINT_DIGITAL) return 0U;
  if (p->rule_count > 0U) {
    return (p->rule_count > POWERLYTICS_MAX_RULES_PER_POINT) ?
           POWERLYTICS_MAX_RULES_PER_POINT :
           p->rule_count;
  }
  return 2U;
}

static uint8_t di_event_rule_at(const powerlytics_point_cfg_t *p,
                                uint8_t index,
                                powerlytics_rule_cfg_t *out)
{
  if (!p || !out || p->kind != POWERLYTICS_POINT_DIGITAL ||
      index >= POWERLYTICS_MAX_RULES_PER_POINT) {
    return 0U;
  }

  if (p->rule_count > 0U) {
    if (index >= p->rule_count) return 0U;
    *out = p->rules[index];
    return out->enabled ? 1U : 0U;
  }

  memset(out, 0, sizeof(*out));
  out->enabled = 1U;
  out->severity = POWERLYTICS_SEVERITY_INFO;
  out->type = (index == 0U) ? POWERLYTICS_RULE_RISING_EDGE : POWERLYTICS_RULE_FALLING_EDGE;
  return 1U;
}

float points_calibrate_u32(uint32_t raw, float scale, float offset)
{
  return ((float)raw * scale) + offset;
}

uint32_t points_counter_delta(uint32_t previous, uint32_t current, uint32_t rollover_at)
{
  if (rollover_at == 0U) rollover_at = 0xFFFFFFFFUL;
  if (current >= previous) return current - previous;
  return (rollover_at - previous) + current + 1UL;
}

static void analog_reset_interval(analog_runtime_t *a)
{
  if (!a) return;
  a->samples = 0U;
  a->sum = 0.0;
  a->min = 0.0f;
  a->max = 0.0f;
  a->min_ts[0] = '\0';
  a->max_ts[0] = '\0';
}

static void analog_sample(analog_runtime_t *a, float value)
{
  if (!a) return;

  char ts[40];
  rtc_get_datetime_strings(ts, sizeof(ts));

  if (a->samples == 0U) {
    a->min = value;
    a->max = value;
    strncpy(a->min_ts, ts, sizeof(a->min_ts) - 1U);
    strncpy(a->max_ts, ts, sizeof(a->max_ts) - 1U);
  } else {
    if (value < a->min) {
      a->min = value;
      strncpy(a->min_ts, ts, sizeof(a->min_ts) - 1U);
    }
    if (value > a->max) {
      a->max = value;
      strncpy(a->max_ts, ts, sizeof(a->max_ts) - 1U);
    }
  }

  a->last = value;
  a->sum += (double)value;
  a->samples++;
  a->seeded = 1U;
}

static const char *severity_name(uint8_t severity)
{
  switch (severity) {
    case POWERLYTICS_SEVERITY_CRITICAL: return "critical";
    case POWERLYTICS_SEVERITY_WARNING: return "warning";
    default: return "info";
  }
}

static void append_float(char *json, int max, int *idx, float value)
{
  /* Three decimals, rounded to nearest (it used to cut off: 23.45 printed 23.449), over the whole 32-bit range
   * (it used to stop at 2147483.647: a uint32 register read 2147483.647 for any larger value). A value that is not
   * a number is sent as 0. The whole part is kept in 32 bits because newlib-nano printf has no 64-bit format. */
  if (value != value) value = 0.0f;
  uint8_t neg = (value < 0.0f) ? 1U : 0U;
  double a = neg ? -(double)value : (double)value;
  if (a > 4294967295.0) a = 4294967295.0;
  uint32_t whole = (uint32_t)a;
  uint32_t milli = (uint32_t)((a - (double)whole) * 1000.0 + 0.5);
  if (milli >= 1000U) {
    milli -= 1000U;
    if (whole < 0xFFFFFFFFUL) whole++;
  }
  if (neg && whole == 0U && milli == 0U) neg = 0U;
  jb_append(json, max, idx, "%s%lu.%03lu", neg ? "-" : "", (unsigned long)whole, (unsigned long)milli);
}

static uint8_t event_queue_has_space(void)
{
  return (uint8_t)(((s_event_w + 1U) % ENGINE_EVENT_QUEUE) != s_event_r);
}

/* extra: optional JSON members (no leading comma) added inside data, e.g.
 * "context":{...} or "reason":"rule_changed". */
static uint8_t event_push_json_x(const char *source,
                                 const char *event_type,
                                 uint8_t severity,
                                 const char *slave_id,
                                 const char *read_id,
                                 float value,
                                 float previous,
                                 float threshold,
                                 const char *extra)
{

  char ts[40];
  rtc_get_datetime_strings(ts, sizeof(ts));

  app_watchdog_force_refresh();
  /* No per-interval event cap: every edge is queued and sent on its own,
   * ahead of telemetry. Only a full queue holds an event back (DI edges
   * stay pending and are retried). eventCapPerInterval is ignored. */
  uint32_t primask = critical_enter();

  uint8_t next = (uint8_t)((s_event_w + 1U) % ENGINE_EVENT_QUEUE);
  if (next == s_event_r) {
    s_events_dropped++;
    critical_exit(primask);
    return 0U;
  }

  char *json = s_event_queue[s_event_w];
  int idx = 0;
  uint32_t event_seq = s_next_event_seq++;

  jb_append(json, ENGINE_EVENT_MAX, &idx,
            "{\"v\":1,\"type\":\"event\",\"eventId\":\"%s-%lu\","
            "\"eventSeq\":%lu,\"telemetrySeq\":%lu,\"imei\":\"%s\","
            "\"configId\":\"%s\",\"ts\":\"%s\",\"source\":\"%s\","
            "\"eventType\":\"%s\",\"severity\":\"%s\",\"data\":{",
            source ? source : "event",
            (unsigned long)event_seq,
            (unsigned long)event_seq,
            (unsigned long)s_next_telemetry_seq,
            s_cfg.imei,
            s_cfg.config_id,
            ts,
            source ? source : "unknown",
            event_type ? event_type : "EVENT",
            severity_name(severity));

  if (slave_id && slave_id[0]) jb_append(json, ENGINE_EVENT_MAX, &idx, "\"slaveId\":\"%s\",", slave_id);
  if (read_id && read_id[0]) jb_append(json, ENGINE_EVENT_MAX, &idx, "\"readId\":\"%s\",", read_id);

  jb_append(json, ENGINE_EVENT_MAX, &idx, "\"value\":");
  append_float(json, ENGINE_EVENT_MAX, &idx, value);
  jb_append(json, ENGINE_EVENT_MAX, &idx, ",\"previousValue\":");
  append_float(json, ENGINE_EVENT_MAX, &idx, previous);
  jb_append(json, ENGINE_EVENT_MAX, &idx, ",\"threshold\":");
  append_float(json, ENGINE_EVENT_MAX, &idx, threshold);
  if (extra && extra[0]) jb_append(json, ENGINE_EVENT_MAX, &idx, ",%s", extra);
  jb_append(json, ENGINE_EVENT_MAX, &idx, "}}");

  if (idx >= (int)ENGINE_EVENT_MAX) {
    json[ENGINE_EVENT_MAX - 1U] = '\0';
    critical_exit(primask);
    return 0U;
  }

  json[idx] = '\0';
  s_events_this_interval++;
  s_event_w = next;
  critical_exit(primask);
  return 1U;
}

/* ---------- Rule context (contextKeys) ---------- */

static int point_index_of_key(const char *key, const char *prefix)
{
  /* "AI_3", "AI3", "ai3", "ai_3" -> 2 */
  if (!key || !prefix) return -1;
  size_t n = strlen(prefix);
  if (strncasecmp(key, prefix, n - 1U) != 0) return -1;
  const char *d = key + (n - 1U);
  if (*d == '_') d++;
  if (*d < '1' || *d > '9') return -1;
  int v = atoi(d);
  return (v >= 1) ? (v - 1) : -1;
}

static uint8_t context_value(const char *key, float *out)
{
  int i = point_index_of_key(key, "AI_");
  if (i >= 0 && i < (int)ENGINE_AI_CHANNELS && s_ai[i].present && s_ai[i].seeded) {
    *out = s_ai[i].last;
    return 1U;
  }
  i = point_index_of_key(key, "DI_");
  if (i >= 0 && i < (int)ENGINE_DI_CHANNELS && s_di[i].present && s_di[i].seeded) {
    *out = (float)s_di[i].last;
    return 1U;
  }
  for (uint8_t si = 0U; si < s_cfg.slave_count && si < MODBUS_MAX_SLAVES; si++) {
    for (uint8_t ri = 0U; ri < s_cfg.slaves[si].read_count && ri < MODBUS_MAX_READS_PER_SLAVE; ri++) {
      const mb_read_item_t *rc = &s_cfg.slaves[si].reads[ri];
      if (strcmp(rc->read_id, key) != 0 && strcmp(rc->tag, key) != 0) continue;
      const modbus_read_runtime_t *rt = &s_mi[si][ri];
      if (!rt->present) return 0U;
      *out = rt->last;
      return 1U;
    }
  }
  return 0U;
}

/* "context":{"AI_2":1.250,"DI_1":1.000} for the keys that have a value now.
 * Keys with no reading yet are sent as null so the cloud can tell. */
static void build_rule_extra(const powerlytics_rule_cfg_t *rule, uint32_t suppressed,
                             char *buf, int max)
{
  int idx = 0;
  buf[0] = '\0';
  if (!rule) return;
  if (rule->context_count > 0U) {
    jb_append(buf, max, &idx, "\"context\":{");
    for (uint8_t k = 0U; k < rule->context_count && k < POWERLYTICS_MAX_CONTEXT_KEYS; k++) {
      float v;
      jb_append(buf, max, &idx, "%s\"%s\":", k ? "," : "", rule->context_keys[k]);
      if (context_value(rule->context_keys[k], &v)) append_float(buf, max, &idx, v);
      else jb_append(buf, max, &idx, "null");
    }
    jb_append(buf, max, &idx, "}");
  }
  if (suppressed > 0U) {
    jb_append(buf, max, &idx, "%s\"suppressed\":%lu", idx ? "," : "", (unsigned long)suppressed);
  }
  if (idx >= max) buf[0] = '\0';
}

/* ---------- Active alarms kept across resets (backup SRAM) ---------- */
/* Each active analog rule is stored as a hash of where it is (point key or
 * slave/read id, rule index) and what it means (type, limits, hysteresis).
 * After a reset or a config redeploy a rule whose hash is in the set starts
 * active, so a condition that is still present is not raised a second time
 * and its recovery is still sent when it clears. Backup SRAM survives
 * resets (watchdog, OTA, modem recovery) and, with VBAT and the backup
 * regulator on, power loss. A bad magic/CRC means nothing is restored. */
#define ALARM_BKP_MAGIC 0x414C4D31UL /* ALM1 */
#define ALARM_BKP_MAX   (ENGINE_MAX_AI_CHANNELS * POWERLYTICS_MAX_RULES_PER_POINT + \
                         MODBUS_MAX_SLAVES * MODBUS_MAX_READS_PER_SLAVE * POWERLYTICS_MAX_RULES_PER_POINT)

typedef struct {
  uint32_t magic;
  uint32_t count;
  uint32_t hash[ALARM_BKP_MAX];
  uint32_t crc;
} alarm_bkp_t;

static alarm_bkp_t *alarm_bkp(void)
{
  return (alarm_bkp_t *)app_board_retained_ram(sizeof(alarm_bkp_t));
}

static uint32_t rule_hash(const char *where1, const char *where2, uint8_t index,
                          const powerlytics_rule_cfg_t *r)
{
  struct {
    char w1[40];
    char w2[40];
    uint8_t index;
    uint8_t type;
    float high;
    float low;
    float hysteresis;
  } k;
  memset(&k, 0, sizeof(k));
  if (where1) strncpy(k.w1, where1, sizeof(k.w1) - 1U);
  if (where2) strncpy(k.w2, where2, sizeof(k.w2) - 1U);
  k.index = index;
  k.type = r->type;
  k.high = r->high;
  k.low = r->low;
  k.hysteresis = r->hysteresis;
  uint32_t h = crc32_sw(&k, sizeof(k));
  if (r->act != 0U) {
    /* An action is part of what the rule is: changing it ends the old relay hold. A rule without one hashes
     * exactly as before 1.0.19, so alarms kept in backup SRAM across the update still match. */
    h ^= crc32_sw(&r->act, sizeof(r->act)) | 1U;
  }
  return h;
}

/* Who holds a relay: a 16-bit identity of the rule, never 0. */
static uint8_t act_usable(const powerlytics_rule_cfg_t *r)
{
  uint8_t relay = POWERLYTICS_ACT_RELAY(r);
  return (relay != 0U && relay != POWERLYTICS_ACT_INVALID && relay <= APP_ACT_MAX_RELAYS) ? 1U : 0U;
}

static uint16_t act_owner(const char *where1, const char *where2, uint8_t index, const powerlytics_rule_cfg_t *r)
{
  return (uint16_t)((rule_hash(where1, where2, index, r) & 0xFFFFUL) | 1U);
}

typedef void (*rule_visit_fn)(const char *source, const char *slave_id, const char *read_id,
                              uint8_t index, const powerlytics_rule_cfg_t *rule,
                              rule_runtime_t *rt, float last, void *ctx);

/* Every enabled analog rule of cfg, with the runtime slot it uses. */
static void visit_analog_rules(const modbus_cfg_t *cfg, rule_visit_fn fn, void *ctx)
{
  if (!cfg || !fn) return;
  for (uint8_t pi = 0U; pi < cfg->point_count && pi < POWERLYTICS_MAX_POINTS; pi++) {
    const powerlytics_point_cfg_t *p = &cfg->points[pi];
    if (!p->enabled || p->kind != POWERLYTICS_POINT_ANALOG) continue;
    int ai = point_index_of_key(p->key, "AI_");
    if (ai < 0 || ai >= (int)ENGINE_AI_CHANNELS) continue;
    for (uint8_t r = 0U; r < p->rule_count && r < POWERLYTICS_MAX_RULES_PER_POINT; r++) {
      if (!p->rules[r].enabled || !app_rule_is_analog(p->rules[r].type)) continue;
      fn(p->key, NULL, NULL, r, &p->rules[r], &s_ai[ai].rules[r], s_ai[ai].last, ctx);
    }
  }
  for (uint8_t si = 0U; si < cfg->slave_count && si < MODBUS_MAX_SLAVES; si++) {
    const mb_slave_cfg_t *sc = &cfg->slaves[si];
    for (uint8_t ri = 0U; ri < sc->read_count && ri < MODBUS_MAX_READS_PER_SLAVE; ri++) {
      const mb_read_item_t *rc = &sc->reads[ri];
      if (rc->kind != POWERLYTICS_MODBUS_KIND_ANALOG) continue;
      for (uint8_t r = 0U; r < rc->rule_count && r < POWERLYTICS_MAX_RULES_PER_POINT; r++) {
        if (!rc->rules[r].enabled || !app_rule_is_analog(rc->rules[r].type)) continue;
        fn("MI_1", sc->unique_slave_id, rc->read_id, r, &rc->rules[r],
           &s_mi[si][ri].analog.rules[r], s_mi[si][ri].last, ctx);
      }
    }
  }
}

typedef struct {
  uint32_t hash[ALARM_BKP_MAX];
  uint32_t count;
} hash_set_t;

static uint8_t hash_set_has(const hash_set_t *set, uint32_t h)
{
  for (uint32_t i = 0U; i < set->count; i++) if (set->hash[i] == h) return 1U;
  return 0U;
}

static void collect_active(const char *source, const char *slave_id, const char *read_id,
                           uint8_t index, const powerlytics_rule_cfg_t *rule,
                           rule_runtime_t *rt, float last, void *ctx)
{
  (void)last;
  hash_set_t *set = (hash_set_t *)ctx;
  if (!app_rule_is_active(rt) || set->count >= ALARM_BKP_MAX) return;
  set->hash[set->count++] = rule_hash(slave_id ? slave_id : source, read_id, index, rule);
}

static void collect_all(const char *source, const char *slave_id, const char *read_id,
                        uint8_t index, const powerlytics_rule_cfg_t *rule,
                        rule_runtime_t *rt, float last, void *ctx)
{
  (void)rt; (void)last;
  hash_set_t *set = (hash_set_t *)ctx;
  if (set->count >= ALARM_BKP_MAX) return;
  set->hash[set->count++] = rule_hash(slave_id ? slave_id : source, read_id, index, rule);
}

static void alarm_state_save(void)
{
  static hash_set_t set;
  vTaskSuspendAll();
  set.count = 0U;
  visit_analog_rules(&s_cfg, collect_active, &set);

  alarm_bkp_t *b = alarm_bkp();
  b->magic = 0U; /* invalid while being written */
  b->count = set.count;
  memcpy(b->hash, set.hash, sizeof(b->hash));
  b->crc = crc32_sw(b->hash, sizeof(b->hash)) ^ b->count;
  b->magic = ALARM_BKP_MAGIC;
  (void)xTaskResumeAll();
}

static uint8_t alarm_state_load(hash_set_t *set)
{
  alarm_bkp_t *b = alarm_bkp();
  set->count = 0U;
  if (b->magic != ALARM_BKP_MAGIC || b->count > ALARM_BKP_MAX) return 0U;
  if ((crc32_sw(b->hash, sizeof(b->hash)) ^ b->count) != b->crc) return 0U;
  set->count = b->count;
  memcpy(set->hash, b->hash, sizeof(set->hash));
  return 1U;
}

static void restore_active(const char *source, const char *slave_id, const char *read_id,
                           uint8_t index, const powerlytics_rule_cfg_t *rule,
                           rule_runtime_t *rt, float last, void *ctx)
{
  (void)last;
  const hash_set_t *set = (const hash_set_t *)ctx;
  if (hash_set_has(set, rule_hash(slave_id ? slave_id : source, read_id, index, rule))) {
    app_rule_restore_active(rt, HAL_GetTick());
    /* The relay went to its safe state at boot: a rule that is still in alarm takes it back. */
    if (act_usable(rule)) {
      app_act_raise(&s_act, (uint8_t)(POWERLYTICS_ACT_RELAY(rule) - 1U), act_owner(slave_id ? slave_id : source, read_id, index, rule), POWERLYTICS_ACT_RAISE(rule));
    }
  }
}

/* A rule that was active and is gone (deleted, disabled, new limits) after
 * a redeploy: tell the cloud the alarm it raised is over. */
static void recover_dropped(const char *source, const char *slave_id, const char *read_id,
                            uint8_t index, const powerlytics_rule_cfg_t *rule,
                            rule_runtime_t *rt, float last, void *ctx)
{
  const hash_set_t *next = (const hash_set_t *)ctx;
  if (!app_rule_is_active(rt)) return;
  if (hash_set_has(next, rule_hash(slave_id ? slave_id : source, read_id, index, rule))) return;
  /* The rule that held a relay is gone: free it, leave its state (nobody knows what is safe now). */
  if (act_usable(rule)) {
    app_act_release(&s_act, (uint8_t)(POWERLYTICS_ACT_RELAY(rule) - 1U), act_owner(slave_id ? slave_id : source, read_id, index, rule));
  }
  float threshold = (rule->type == POWERLYTICS_RULE_THRESHOLD_LOW) ? rule->low : rule->high;
  if (rule->type == POWERLYTICS_RULE_OUT_OF_RANGE || rule->type == POWERLYTICS_RULE_IN_RANGE) {
    threshold = (last < rule->low) ? rule->low : rule->high;
  }
  (void)event_push_json_x(source, "AI_RECOVERY", rule->severity, slave_id, read_id,
                          last, last, threshold, "\"reason\":\"rule_changed\"");
}

/* ,"act":"RO_1=0": what the rule does to its relay on this edge, for the event (the relay's own report shows
 * what really happened). */
static void append_act_extra(const powerlytics_rule_cfg_t *cfg, app_rule_ev_t ev, char *buf, int max)
{
  if (!cfg || !act_usable(cfg)) return;
  int idx = (int)strlen(buf);
  if (ev == RULE_EV_RAISE) {
    jb_append(buf, max, &idx, "%s\"act\":\"RO_%u=%u\"", idx ? "," : "", (unsigned)POWERLYTICS_ACT_RELAY(cfg), (unsigned)POWERLYTICS_ACT_RAISE(cfg));
  } else if (POWERLYTICS_ACT_HAS_CLEAR(cfg)) {
    jb_append(buf, max, &idx, "%s\"act\":\"RO_%u=%u\"", idx ? "," : "", (unsigned)POWERLYTICS_ACT_RELAY(cfg), (unsigned)POWERLYTICS_ACT_CLEAR(cfg));
  }
}

static void evaluate_threshold_rule(const char *source,
                                    const char *slave_id,
                                    const char *read_id,
                                    const powerlytics_rule_cfg_t *cfg,
                                    rule_runtime_t *rt,
                                    float value,
                                    uint8_t index)
{
  app_rule_out_t out;
  app_rule_ev_t ev = app_rule_step(cfg, rt, value, HAL_GetTick(), &out);
  if (ev == RULE_EV_NONE) return;

  /* Only a queued event changes the rule's state; a full queue leaves it
   * pending and the next sample tries again (not counted as a drop). */
  if (!event_queue_has_space()) return;

  char extra[128];
  build_rule_extra(cfg, 0U, extra, (int)sizeof(extra));
  append_act_extra(cfg, ev, extra, (int)sizeof(extra));
  uint32_t now = HAL_GetTick();
  if (event_push_json_x(source, out.event_type, cfg->severity, slave_id, read_id,
                        value, out.previous, out.threshold, extra[0] ? extra : NULL)) {
    /* The alarm is now known to the cloud: act on the relay (written by the service below, retried until accepted). */
    if (act_usable(cfg)) {
      uint8_t relay = (uint8_t)(POWERLYTICS_ACT_RELAY(cfg) - 1U);
      uint16_t owner = act_owner(slave_id ? slave_id : source, read_id, index, cfg);
      if (ev == RULE_EV_RAISE) app_act_raise(&s_act, relay, owner, POWERLYTICS_ACT_RAISE(cfg));
      else (void)app_act_clear(&s_act, relay, owner, POWERLYTICS_ACT_HAS_CLEAR(cfg) ? (int8_t)POWERLYTICS_ACT_CLEAR(cfg) : (int8_t)-1);
      print("[RULE] %s %s -> RO_%u %s\r\n", source, ev == RULE_EV_RAISE ? "raise" : "clear", (unsigned)POWERLYTICS_ACT_RELAY(cfg),
            ev == RULE_EV_RAISE ? (POWERLYTICS_ACT_RAISE(cfg) ? "ON" : "OFF") : (POWERLYTICS_ACT_HAS_CLEAR(cfg) ? (POWERLYTICS_ACT_CLEAR(cfg) ? "ON" : "OFF") : "unchanged"));
    }
    if (app_rule_commit(rt, ev, now)) {
      print("[RULE] %s %s chattering: recovery held %lu s\r\n", source,
            out.event_type, (unsigned long)(RULE_CHATTER_HOLD_MS / 1000UL));
    }
    alarm_state_save();
  }
}

static void evaluate_analog_rules(const char *source,
                                  const char *slave_id,
                                  const char *read_id,
                                  const powerlytics_rule_cfg_t *rules,
                                  rule_runtime_t *rt,
                                  uint8_t count,
                                  float value)
{
  for (uint8_t i = 0U; i < count && i < POWERLYTICS_MAX_RULES_PER_POINT; i++) {
    evaluate_threshold_rule(source, slave_id, read_id, &rules[i], &rt[i], value, i);
  }
}

/* Loop current in mA from the voltage across the burden resistor. A reading just past an end of the range is shown
 * as that end (3.8 mA on a 4-20 loop is 4 mA); anything further out is sent as measured, so a broken wire or a
 * fault stays visible. */
static float current_input_ma(uint32_t mv, uint16_t range)
{
  float ma = (float)mv / BOARD_AI_SHUNT_OHMS;
  float low = (range == POWERLYTICS_CURRENT_4_20) ? 4.0f : 0.0f;
  float high = (range == POWERLYTICS_CURRENT_0_24) ? 24.0f : 20.0f;
  if (ma < low && ma >= low - 0.2f) return low;
  if (ma > high && ma <= high + 0.5f) return high;
  return ma;
}

static void sample_ai_values(const uint32_t mv[10])
{
  if (!mv) return;

  for (uint8_t i = 0U; i < ENGINE_AI_CHANNELS; i++) {
    powerlytics_point_cfg_t tmp;
    const powerlytics_point_cfg_t *p = point_or_default("AI_", i, POWERLYTICS_POINT_ANALOG, &tmp);
    if (!p || p->kind != POWERLYTICS_POINT_ANALOG) continue;

    float calibrated = (p->current_range != POWERLYTICS_CURRENT_NONE && i < BOARD_AI_CURRENT_CHANNELS)
                         ? current_input_ma(mv[i], p->current_range) * p->scale + p->offset
                         : points_calibrate_u32(mv[i], p->scale, p->offset);
    uint32_t primask = critical_enter();
    s_ai[i].present = 1U;
    analog_sample(&s_ai[i], calibrated);
    critical_exit(primask);

    evaluate_analog_rules(p->key, NULL, NULL, p->rules, s_ai[i].rules, p->rule_count, calibrated);
  }
}

static uint8_t sample_ai_pending(void)
{
  uint32_t mv[10] = {0};
  uint8_t consumed = 0U;

  while (app_adc_pop_sample_mv(mv)) {
    sample_ai_values(mv);
    consumed = 1U;
  }

  return consumed;
}

static void sample_ai_once_blocking(void)
{
  uint32_t mv[10] = {0};
  app_adc_read_all_mv(mv);
  sample_ai_values(mv);
}

static void flush_di_events(void)
{
  for (uint8_t i = 0U; i < ENGINE_DI_CHANNELS; i++) {
    app_watchdog_force_refresh();
    powerlytics_point_cfg_t tmp;
    const powerlytics_point_cfg_t *p = point_or_default("DI_", i, POWERLYTICS_POINT_DIGITAL, &tmp);
    if (!p || p->kind != POWERLYTICS_POINT_DIGITAL) continue;

    uint8_t rule_count = di_event_rule_count(p);
    for (uint8_t r = 0U; r < rule_count; r++) {
      uint8_t pending;
      uint8_t previous;
      uint8_t current;
      powerlytics_rule_cfg_t rule;

      uint32_t primask = critical_enter();
      pending = s_di_event_pending[i][r];
      previous = s_di_event_previous[i][r];
      current = s_di_event_current[i][r];
      s_di_event_pending[i][r] = 0U;
      critical_exit(primask);

      if (!pending || !di_event_rule_at(p, r, &rule)) continue;

      uint32_t now = HAL_GetTick();
      if (rule.debounce_ms > 0U && s_di_rule_sent[i][r] &&
          (uint32_t)(now - s_di_rule_last_ms[i][r]) < rule.debounce_ms) {
        s_di_rule_suppressed[i][r]++;
        continue;
      }

      char extra[128];
      build_rule_extra(&rule, s_di_rule_suppressed[i][r], extra, (int)sizeof(extra));
      uint8_t queued = 0U;
      if (rule.type == POWERLYTICS_RULE_RISING_EDGE) {
        queued = event_push_json_x(p->key, "DI_RISING_EDGE", rule.severity,
                                   NULL, NULL, (float)current, (float)previous, 1.0f,
                                   extra[0] ? extra : NULL);
      } else if (rule.type == POWERLYTICS_RULE_FALLING_EDGE) {
        queued = event_push_json_x(p->key, "DI_FALLING_EDGE", rule.severity,
                                   NULL, NULL, (float)current, (float)previous, 0.0f,
                                   extra[0] ? extra : NULL);
      }

      if (queued) {
        s_di_rule_last_ms[i][r] = now;
        s_di_rule_sent[i][r] = 1U;
        s_di_rule_suppressed[i][r] = 0U;
      } else {
        primask = critical_enter();
        if (!s_di_event_pending[i][r]) {
          s_di_event_previous[i][r] = previous;
          s_di_event_current[i][r] = current;
          s_di_event_pending[i][r] = 1U;
        }
        critical_exit(primask);
      }
    }
  }
}

static HAL_StatusTypeDef mb_read_by_func(uint8_t func,
                                         uint8_t slave_id,
                                         uint16_t start,
                                         uint16_t qty,
                                         uint32_t timeout_ms,
                                         uint16_t *out_regs)
{
  if (!s_mbm) return HAL_ERROR;

  if (func == 1U) return mbm_read_coils_01(s_mbm, slave_id, start, qty, timeout_ms, out_regs);
  if (func == 2U) return mbm_read_discrete_inputs_02(s_mbm, slave_id, start, qty, timeout_ms, out_regs);
  if (func == 3U) return mbm_read_holding_03(s_mbm, slave_id, start, qty, timeout_ms, out_regs);
  if (func == 4U) return mbm_read_input_04(s_mbm, slave_id, start, qty, timeout_ms, out_regs);
  return HAL_ERROR;
}

/* One register: BADC and DCBA mean the two bytes arrive swapped (ABCD and CDAB leave a single register as it is). */
static uint16_t modbus_reg16(const mb_read_item_t *rc, const uint16_t *regs)
{
  uint16_t r = regs[0];
  if (rc->qty <= 1U && (rc->endianness == POWERLYTICS_ENDIAN_BADC || rc->endianness == POWERLYTICS_ENDIAN_DCBA)) {
    r = (uint16_t)((r << 8) | (r >> 8));
  }
  return r;
}

static uint32_t modbus_decode_u32(const mb_read_item_t *rc, const uint16_t *regs)
{
  if (!rc || !regs) return 0U;

  uint32_t v32 = ((uint32_t)regs[0] << 16);
  if (rc->qty > 1U) v32 |= regs[1];
  else v32 = modbus_reg16(rc, regs);

  if (rc->qty >= 2U) {
    uint8_t a = (uint8_t)(regs[0] >> 8);
    uint8_t b = (uint8_t)(regs[0] & 0xFFU);
    uint8_t c = (uint8_t)(regs[1] >> 8);
    uint8_t d = (uint8_t)(regs[1] & 0xFFU);
    switch (rc->endianness) {
      case POWERLYTICS_ENDIAN_BADC: v32 = ((uint32_t)b << 24) | ((uint32_t)a << 16) | ((uint32_t)d << 8) | c; break;
      case POWERLYTICS_ENDIAN_CDAB: v32 = ((uint32_t)c << 24) | ((uint32_t)d << 16) | ((uint32_t)a << 8) | b; break;
      case POWERLYTICS_ENDIAN_DCBA: v32 = ((uint32_t)d << 24) | ((uint32_t)c << 16) | ((uint32_t)b << 8) | a; break;
      default: v32 = ((uint32_t)a << 24) | ((uint32_t)b << 16) | ((uint32_t)c << 8) | d; break;
    }
  }

  return v32;
}

static float modbus_decode_value(const mb_read_item_t *rc, const uint16_t *regs)
{
  if (!rc || !regs) return 0.0f;

  uint32_t v32 = modbus_decode_u32(rc, regs);
  uint16_t r16 = modbus_reg16(rc, regs);
  float raw = 0.0f;
  switch (rc->data_type) {
    case POWERLYTICS_DTYPE_INT16: raw = (float)((int16_t)r16); break;
    case POWERLYTICS_DTYPE_UINT32: raw = (float)v32; break;
    case POWERLYTICS_DTYPE_INT32: raw = (float)((int32_t)v32); break;
    case POWERLYTICS_DTYPE_FLOAT32: {
      union { uint32_t u; float f; } cvt;
      cvt.u = v32;
      raw = cvt.f;
      break;
    }
    case POWERLYTICS_DTYPE_BOOL:
    case POWERLYTICS_DTYPE_BIT:
      raw = ((r16 & (uint16_t)(1UL << (rc->bit_index & 0x0FU))) != 0U) ? 1.0f : 0.0f;
      break;
    default:
      raw = (float)r16;
      break;
  }

  return (raw * rc->scale) + rc->offset;
}

static HAL_StatusTypeDef mb_apply_slave_serial(const mb_slave_cfg_t *sc)
{
  if (!s_mbm || !sc) return HAL_ERROR;
  return mbm_configure_serial(s_mbm,
                              sc->baud ? sc->baud : 9600UL,
                              sc->data_bits ? sc->data_bits : 8U,
                              (sc->stop_bits == 2U) ? 2U : 1U,
                              (sc->parity <= 2U) ? sc->parity : 0U);
}

static uint8_t update_modbus_digital(modbus_read_runtime_t *rt,
                                     float value,
                                     uint8_t *previous_out,
                                     uint8_t *current_out)
{
  if (!rt) return 0U;
  uint32_t now = HAL_GetTick();
  uint8_t current = (value != 0.0f) ? 1U : 0U;

  if (!rt->seeded) {
    rt->seeded = 1U;
    rt->last = value;
    rt->previous = value;
    rt->last_edge_ms = now;
    return 0U;
  }

  if (((uint8_t)rt->last) != current) {
    uint8_t previous = ((uint8_t)rt->last) ? 1U : 0U;
    rt->transitions++;
    if (previous != 0U) rt->on_duration_ms += now - rt->last_edge_ms;
    rt->last_edge_ms = now;
    rt->previous = rt->last;
    rt->last = value;
    if (previous_out) *previous_out = previous;
    if (current_out) *current_out = current;
    return 1U;
  }

  return 0U;
}

static void evaluate_modbus_digital_rules(const mb_read_item_t *rc,
                                           const mb_slave_cfg_t *sc,
                                           uint8_t previous,
                                           uint8_t current)
{
  if (!rc || !sc) return;

  for (uint8_t i = 0U; i < rc->rule_count && i < POWERLYTICS_MAX_RULES_PER_POINT; i++) {
    const powerlytics_rule_cfg_t *rule = &rc->rules[i];
    if (!rule->enabled) continue;

    char extra[128];
    build_rule_extra(rule, 0U, extra, (int)sizeof(extra));
    if (rule->type == POWERLYTICS_RULE_RISING_EDGE && previous == 0U && current == 1U) {
      (void)event_push_json_x("MI_1", "DI_RISING_EDGE", rule->severity,
                              sc->unique_slave_id, rc->read_id,
                              1.0f, 0.0f, 1.0f, extra[0] ? extra : NULL);
    } else if (rule->type == POWERLYTICS_RULE_FALLING_EDGE && previous == 1U && current == 0U) {
      (void)event_push_json_x("MI_1", "DI_FALLING_EDGE", rule->severity,
                              sc->unique_slave_id, rc->read_id,
                              0.0f, 1.0f, 0.0f, extra[0] ? extra : NULL);
    }
  }
}

/* Takes one read's registers (already fetched, alone or as part of a group) into its runtime state and rules. */
static void mb_apply_read(uint8_t si, uint8_t ri, const uint16_t *regs)
{
  const mb_slave_cfg_t *sc = &s_cfg.slaves[si];
  const mb_read_item_t *rc = &sc->reads[ri];
  float value = modbus_decode_value(rc, regs);
  modbus_read_runtime_t *rt = &s_mi[si][ri];
  rt->retry_attempt = 0U;
  uint8_t digital_changed = 0U;
  uint8_t digital_previous = 0U;
  uint8_t digital_current = 0U;
  uint32_t primask = critical_enter();
  rt->present = 1U;
  if (rc->kind == POWERLYTICS_MODBUS_KIND_ANALOG) {
    analog_sample(&rt->analog, value);
    rt->last = value;
  } else if (rc->kind == POWERLYTICS_MODBUS_KIND_COUNTER) {
    uint32_t current = modbus_decode_u32(rc, regs);
    if (!rt->seeded) {
      rt->counter_baseline = current;
      rt->seeded = 1U;
    }
    rt->counter_last = current;
    rt->last = value;
  } else if (rc->kind == POWERLYTICS_MODBUS_KIND_DIGITAL) {
    digital_changed = update_modbus_digital(rt, value,
                                             &digital_previous,
                                             &digital_current);
  } else {
    rt->raw_last = modbus_decode_u32(rc, regs);
    rt->last = value;
    rt->seeded = 1U;
  }
  critical_exit(primask);

  if (rc->kind == POWERLYTICS_MODBUS_KIND_ANALOG) {
    evaluate_analog_rules("MI_1", sc->unique_slave_id, rc->read_id,
                          rc->rules, rt->analog.rules, rc->rule_count, value);
  } else if (rc->kind == POWERLYTICS_MODBUS_KIND_DIGITAL && digital_changed) {
    evaluate_modbus_digital_rules(rc, sc, digital_previous, digital_current);
  }
}

static void poll_one_modbus_due(uint32_t now)
{
  if (!s_cfg_valid || s_cfg.slave_count == 0U || !s_mbm) return;

  /* Start after the slave served last, so a slave that is slow or silent cannot keep the others waiting. */
  static uint8_t s_next_slave;
  for (uint8_t k = 0U; k < s_cfg.slave_count; k++) {
    uint8_t si = (uint8_t)((s_next_slave + k) % s_cfg.slave_count);
    const mb_slave_cfg_t *sc = &s_cfg.slaves[si];
    uint32_t interval = sc->interval_ms ? sc->interval_ms : ENGINE_MODBUS_DEFAULT_INTERVAL_MS;
    if ((int32_t)(now - s_modbus_next_poll[si]) < 0) continue;

    if (sc->read_count == 0U) {
      s_modbus_next_poll[si] = now + interval;
      continue;
    }
    s_next_slave = (uint8_t)((si + 1U) % s_cfg.slave_count);

    uint8_t gi = s_modbus_next_read[si];
    if (gi >= s_mb_group_count[si]) gi = 0U;
    const mb_group_t *g = &s_mb_groups[si][gi];
    uint16_t qty = g->qty;
    if (qty > ENGINE_MB_REG_MAX) qty = ENGINE_MB_REG_MAX;
    uint8_t first_ri = s_mb_order[si][g->first];

    HAL_StatusTypeDef st = HAL_ERROR;
    if (mb_apply_slave_serial(sc) == HAL_OK) {
      st = mb_read_by_func(g->func, sc->slave_id, g->start, qty,
                           sc->timeout_ms ? sc->timeout_ms : ENGINE_MODBUS_DEFAULT_TIMEOUT_MS,
                           s_mb_regs);
    }

    if (st == HAL_OK) {
      s_mi[si][first_ri].retry_attempt = 0U;
      for (uint8_t k = 0U; k < g->count; k++) {
        uint8_t ri = s_mb_order[si][g->first + k];
        mb_apply_read(si, ri, &s_mb_regs[sc->reads[ri].start_reg - g->start]);
      }
    } else if (st == HAL_ERROR && g->count > 1U) {
      /* The meter answered but refused the grouped request (exception, e.g. a reserved address in the gap): read
       * these registers one by one from now on, until the next configuration. Nothing is marked missing yet. */
      print("[MODBUS] slave %u refused fc%u %u+%u, reading its %u registers one by one\r\n", (unsigned)sc->slave_id,
            (unsigned)g->func, (unsigned)g->start, (unsigned)qty, (unsigned)g->count);
      for (uint8_t k = 0U; k < g->count; k++) s_mb_solo[si][s_mb_order[si][g->first + k]] = 1U;
      s_mb_group_count[si] = mb_plan_groups(sc->reads, sc->read_count, s_mb_solo[si], s_mb_groups[si], s_mb_order[si]);
      s_modbus_next_read[si] = 0U;
      s_modbus_next_poll[si] = HAL_GetTick() + 10U;
      return;
    } else {
      modbus_read_runtime_t *rt = &s_mi[si][first_ri];
      if (rt->retry_attempt < sc->retries) {
        rt->retry_attempt++;
        s_modbus_next_poll[si] = HAL_GetTick() + 10U; /* now was taken before the transaction */
        return;
      }
      rt->retry_attempt = 0U;
      /* Every try failed (no answer, bad CRC, exception): these registers have no current value. They are left out of
       * the telemetry until a read succeeds again, rather than reporting the old value or a 0 as if it were live. */
      for (uint8_t k = 0U; k < g->count; k++) s_mi[si][s_mb_order[si][g->first + k]].present = 0U;
    }

    s_modbus_next_read[si] = (uint8_t)((gi + 1U) % s_mb_group_count[si]);
    s_modbus_next_poll[si] = HAL_GetTick() + interval;
    return;
  }
}


/* ---------- Modbus write control ---------- */

typedef struct {
  volatile uint8_t state;           /* 0 idle, 1 queued, 2 result ready */
  uint8_t  si, wi;
  uint32_t queued_ms;
  float    value;
  char     act_id[40];
  const char *status;
  const char *reason;
  char     readback[24];
} mbw_job_t;

static mbw_job_t s_mbw;

#define MBW_MAX_QUEUE_AGE_MS 30000UL

static uint8_t mbw_slave_online(uint8_t si)
{
  const mb_slave_cfg_t *sc = &s_cfg.slaves[si];
  if (sc->read_count == 0U) return 1U;
  for (uint8_t r = 0U; r < sc->read_count; r++) if (s_mi[si][r].present) return 1U;
  return 0U;
}

/* Value in screen units as text with 3 decimals (no float printf). */
static void mbw_format(char *out, size_t n, float v)
{
  int idx = 0;
  char tmp[24];
  append_float(tmp, (int)sizeof(tmp), &idx, v);
  if (idx < 0) idx = 0;
  if ((size_t)idx >= n) idx = (int)n - 1;
  memcpy(out, tmp, (size_t)idx);
  out[idx] = '\0';
}

uint8_t points_engine_modbus_write_submit(const char *act_id, const char *write_id, double value, const char **reason)
{
  const char *why = "unknown_write_point";
  if (!s_cfg_valid || !act_id || !write_id) { if (reason) *reason = why; return 0U; }
  for (uint8_t si = 0U; si < s_cfg.slave_count; si++) {
    const mb_slave_cfg_t *sc = &s_cfg.slaves[si];
    for (uint8_t wi = 0U; wi < s_cfg.write_count[si]; wi++) {
      const mb_write_item_t *w = &s_cfg.writes[si][wi];
      if (strncmp(w->write_id, write_id, sizeof(w->write_id)) != 0) continue;
      if (!w->enabled) { why = "not_writable"; goto fail; }
      if (value != value || value < (double)w->min - 1e-6 || value > (double)w->max + 1e-6) { why = "out_of_range"; goto fail; }
      if (w->step > 0.0f) {
        double q = (value - (double)w->min) / (double)w->step;
        double d = q - (double)(int32_t)(q + (q < 0 ? -0.5 : 0.5));
        if (d < 0) d = -d;
        if (d > 1e-4) { why = "bad_step"; goto fail; }
      }
      if (!mbw_slave_online(si)) { why = "slave_offline"; goto fail; }
      if (s_mbw.state != 0U) { why = "busy"; goto fail; }
      strncpy(s_mbw.act_id, act_id, sizeof(s_mbw.act_id) - 1U);
      s_mbw.act_id[sizeof(s_mbw.act_id) - 1U] = '\0';
      s_mbw.si = si; s_mbw.wi = wi; s_mbw.value = (float)value;
      s_mbw.queued_ms = HAL_GetTick();
      __asm volatile("" ::: "memory");
      s_mbw.state = 1U;
      return 1U;
    }
  }
fail:
  if (reason) *reason = why;
  return 0U;
}

uint8_t points_engine_modbus_write_take_result(char *act_id, size_t id_size, const char **status,
                                                        const char **reason, char *readback, size_t rb_size)
{
  if (s_mbw.state != 2U) return 0U;
  if (act_id && id_size) { strncpy(act_id, s_mbw.act_id, id_size - 1U); act_id[id_size - 1U] = '\0'; }
  if (status) *status = s_mbw.status;
  if (reason) *reason = s_mbw.reason;
  if (readback && rb_size) { strncpy(readback, s_mbw.readback, rb_size - 1U); readback[rb_size - 1U] = '\0'; }
  s_mbw.state = 0U;
  return 1U;
}

/* raw 32 bits of a register value for the write point's data type */
static uint32_t mbw_raw32(const mb_write_item_t *w, float screen)
{
  double raw = ((double)screen - (double)w->offset) / (double)w->scale;
  switch (w->data_type) {
    case POWERLYTICS_DTYPE_FLOAT32: { union { uint32_t u; float f; } c; c.f = (float)raw; return c.u; }
    case POWERLYTICS_DTYPE_INT16:
    case POWERLYTICS_DTYPE_INT32: { int32_t v = (int32_t)(raw + (raw < 0 ? -0.5 : 0.5)); return (uint32_t)v; }
    default: { if (raw < 0) raw = 0; return (uint32_t)(raw + 0.5); }
  }
}

static uint8_t mbw_is32(const mb_write_item_t *w)
{
  return (w->data_type == POWERLYTICS_DTYPE_UINT32 || w->data_type == POWERLYTICS_DTYPE_INT32 ||
          w->data_type == POWERLYTICS_DTYPE_FLOAT32) ? 1U : 0U;
}

/* 32-bit raw to the two registers on the wire, and back (same byte orders as reads). */
static void mbw_regs_from_u32(const mb_write_item_t *w, uint32_t v, uint16_t *r)
{
  uint8_t a = (uint8_t)(v >> 24), b = (uint8_t)(v >> 16), c = (uint8_t)(v >> 8), d = (uint8_t)v;
  switch (w->endianness) {
    case POWERLYTICS_ENDIAN_BADC: r[0] = (uint16_t)((b << 8) | a); r[1] = (uint16_t)((d << 8) | c); break;
    case POWERLYTICS_ENDIAN_CDAB: r[0] = (uint16_t)((c << 8) | d); r[1] = (uint16_t)((a << 8) | b); break;
    case POWERLYTICS_ENDIAN_DCBA: r[0] = (uint16_t)((d << 8) | c); r[1] = (uint16_t)((b << 8) | a); break;
    default: r[0] = (uint16_t)((a << 8) | b); r[1] = (uint16_t)((c << 8) | d); break;
  }
}

static uint32_t mbw_u32_from_regs(const mb_write_item_t *w, const uint16_t *r)
{
  uint8_t a = (uint8_t)(r[0] >> 8), b = (uint8_t)r[0], c = (uint8_t)(r[1] >> 8), d = (uint8_t)r[1];
  switch (w->endianness) {
    case POWERLYTICS_ENDIAN_BADC: return ((uint32_t)b << 24) | ((uint32_t)a << 16) | ((uint32_t)d << 8) | c;
    case POWERLYTICS_ENDIAN_CDAB: return ((uint32_t)c << 24) | ((uint32_t)d << 16) | ((uint32_t)a << 8) | b;
    case POWERLYTICS_ENDIAN_DCBA: return ((uint32_t)d << 24) | ((uint32_t)c << 16) | ((uint32_t)b << 8) | a;
    default: return ((uint32_t)a << 24) | ((uint32_t)b << 16) | ((uint32_t)c << 8) | d;
  }
}

static float mbw_screen_from_raw(const mb_write_item_t *w, uint32_t raw32)
{
  float raw;
  switch (w->data_type) {
    case POWERLYTICS_DTYPE_FLOAT32: { union { uint32_t u; float f; } c; c.u = raw32; raw = c.f; break; }
    case POWERLYTICS_DTYPE_INT16: raw = (float)(int16_t)raw32; break;
    case POWERLYTICS_DTYPE_INT32: raw = (float)(int32_t)raw32; break;
    default: raw = (float)raw32; break;
  }
  return raw * w->scale + w->offset;
}

static const char *mbw_fail_reason(HAL_StatusTypeDef st)
{
  if (st == HAL_TIMEOUT) return "modbus_timeout";
  switch (s_mbm->last_exc) {
    case 1U: return "modbus_exception_01";
    case 2U: return "modbus_exception_02";
    case 3U: return "modbus_exception_03";
    case 4U: return "modbus_exception_04";
    default: return "modbus_error";
  }
}

static void mbw_finish(const char *status, const char *reason)
{
  s_mbw.status = status;
  s_mbw.reason = reason;
  __asm volatile("" ::: "memory");
  s_mbw.state = 2U;
}

/* Runs from the Modbus task, between polls. One write, no retry; reads the value back. */
static void mbw_service(void)
{
  if (s_mbw.state != 1U) return;
  s_mbw.readback[0] = '\0';
  if (!s_cfg_valid || s_mbw.si >= s_cfg.slave_count || s_mbw.wi >= s_cfg.write_count[s_mbw.si]) {
    mbw_finish("FAILED", "config_changed");
    return;
  }
  if ((HAL_GetTick() - s_mbw.queued_ms) > MBW_MAX_QUEUE_AGE_MS) { mbw_finish("FAILED", "expired"); return; }

  const mb_slave_cfg_t *sc = &s_cfg.slaves[s_mbw.si];
  const mb_write_item_t *w = &s_cfg.writes[s_mbw.si][s_mbw.wi];
  uint32_t tmo = sc->timeout_ms ? sc->timeout_ms : ENGINE_MODBUS_DEFAULT_TIMEOUT_MS;

  if (mb_apply_slave_serial(sc) != HAL_OK) { mbw_finish("FAILED", "modbus_error"); return; }

  HAL_StatusTypeDef st;
  uint16_t regs[2] = {0U, 0U};
  uint32_t want = 0U;
  uint16_t back[2] = {0U, 0U};

  if (w->func == MB_WRITE_FUNC_COIL) {
    want = (s_mbw.value != 0.0f) ? 1U : 0U;
    st = mbm_write_single_coil_05(s_mbm, sc->slave_id, w->addr, (uint8_t)want, tmo);
  } else if (mbw_is32(w)) {
    want = mbw_raw32(w, s_mbw.value);
    mbw_regs_from_u32(w, want, regs);
    st = mbm_write_multi_regs_16(s_mbm, sc->slave_id, w->addr, regs, 2U, tmo);
  } else {
    uint16_t r16 = (uint16_t)mbw_raw32(w, s_mbw.value);
    want = r16;
    if (w->endianness == POWERLYTICS_ENDIAN_BADC || w->endianness == POWERLYTICS_ENDIAN_DCBA) r16 = (uint16_t)((r16 << 8) | (r16 >> 8));
    st = mbm_write_single_reg_06(s_mbm, sc->slave_id, w->addr, r16, tmo);
  }
  if (st != HAL_OK) { mbw_finish("FAILED", mbw_fail_reason(st)); return; }

  /* Read back the same address and compare with what was written. */
  uint8_t n = (w->func == MB_WRITE_FUNC_HOLDING && mbw_is32(w)) ? 2U : 1U;
  HAL_StatusTypeDef rs = mb_read_by_func(w->func == MB_WRITE_FUNC_COIL ? 1U : 3U, sc->slave_id, w->addr, n, tmo, back);
  if (rs != HAL_OK) { mbw_finish("FAILED", "readback_failed"); return; }

  uint32_t got;
  if (w->func == MB_WRITE_FUNC_COIL) got = back[0] ? 1U : 0U;
  else if (n == 2U) got = mbw_u32_from_regs(w, back);
  else {
    got = back[0];
    if (w->endianness == POWERLYTICS_ENDIAN_BADC || w->endianness == POWERLYTICS_ENDIAN_DCBA) got = (uint16_t)((got << 8) | (got >> 8));
  }
  float shown = (w->func == MB_WRITE_FUNC_COIL) ? (float)got : mbw_screen_from_raw(w, got);
  mbw_format(s_mbw.readback, sizeof(s_mbw.readback), shown);
  if (w->func == MB_WRITE_FUNC_HOLDING && !mbw_is32(w)) got &= 0xFFFFU;
  if (got != want) { mbw_finish("FAILED", "readback_mismatch"); return; }
  mbw_finish("ACKED", NULL);
}

void points_engine_set_flash(W25Q_Handle *flash)
{
  s_flash = flash;
  seq_load();
}

void points_engine_init(mbm_t *mbm)
{
  s_mbm = mbm;
  s_next_sample_ms = HAL_GetTick();
  /* s_act is not reset here: the configuration is applied (and a rule still in alarm re-takes its relay) before
   * the engine is initialised at boot, and the static is zero at start-up. */
}

/* The last telemetry snapshot built for the cloud (NULL before the first):
 * the SD log copies this instead of building its own, which used to take a
 * seq number and reset the transition counters and min/max windows. */
const char *points_engine_last_telemetry(uint32_t *seq)
{
  if (!s_last_built_valid) return NULL;
  if (seq) *seq = s_last_built_seq;
  return s_telemetry_json;
}

uint8_t points_engine_reported_relays(uint8_t *mask)
{
  if (mask) *mask = s_reported_relays;
  return s_reported_relays_valid;
}

uint16_t points_engine_relay_flags(void)
{
  return s_cfg_valid ? s_cfg.reserved_flags : 0U;
}

void points_engine_apply_config(const modbus_cfg_t *cfg)
{
  if (!cfg) return;

  /* Alarm state across the change: rules that still mean the same thing stay
   * active (no second raise); active rules that are gone send a recovery
   * with reason rule_changed. On the first apply after a reset the active
   * set comes from backup SRAM. */
  static hash_set_t next_rules;
  static hash_set_t active;
  next_rules.count = 0U;
  active.count = 0U;
  visit_analog_rules(cfg, collect_all, &next_rules);
  if (s_cfg_valid) {
    visit_analog_rules(&s_cfg, recover_dropped, &next_rules);
    visit_analog_rules(&s_cfg, collect_active, &active);
  } else if (alarm_state_load(&active) && active.count > 0U) {
    print("[ENGINE] %lu active alarm(s) restored after reset\r\n", (unsigned long)active.count);
  }

  uint32_t primask = critical_enter();
  s_cfg = *cfg;
  s_cfg_valid = 1U;
  memset(s_di, 0, sizeof(s_di));
  memset(s_ai, 0, sizeof(s_ai));
  memset(s_mi, 0, sizeof(s_mi));
  memset(s_di_rule_sent, 0, sizeof(s_di_rule_sent));
  memset(s_di_rule_suppressed, 0, sizeof(s_di_rule_suppressed));
  memset(s_modbus_next_poll, 0, sizeof(s_modbus_next_poll));
  memset(s_modbus_next_read, 0, sizeof(s_modbus_next_read));
  memset(s_mb_solo, 0, sizeof(s_mb_solo));
  for (uint8_t si = 0U; si < s_cfg.slave_count && si < MODBUS_MAX_SLAVES; si++) {
    s_mb_group_count[si] = mb_plan_groups(s_cfg.slaves[si].reads, s_cfg.slaves[si].read_count, s_mb_solo[si],
                                          s_mb_groups[si], s_mb_order[si]);
  }
  s_events_this_interval = 0U;
  s_next_sample_ms = HAL_GetTick();
  critical_exit(primask);

  visit_analog_rules(&s_cfg, restore_active, &active);
  alarm_state_save();

  /* The input mode decides what a pin level means, so it must be set before the inputs are read for the first state. */
  app_pulse_set_input_mode(MODBUS_CFG_INPUT_DRY(&s_cfg) ? APP_INPUT_MODE_DRY : APP_INPUT_MODE_WET);
  uint8_t d[8] = {0};
  app_di_read_all(d);
  uint32_t now = HAL_GetTick();
  for (uint8_t i = 0U; i < ENGINE_DI_CHANNELS; i++) {
    powerlytics_point_cfg_t tmp;
    const powerlytics_point_cfg_t *p = point_or_default("DI_", i, POWERLYTICS_POINT_DIGITAL, &tmp);
    if (!p || p->kind != POWERLYTICS_POINT_DIGITAL) continue;
    s_di[i].present = 1U;
    s_di[i].last = p->active_high ? d[i] : !d[i];
    s_di[i].seeded = 1U;
    s_di[i].last_edge_ms = now;
  }

  /* Pulse counters P1/P2 are DI_<BOARD_PULSE_FIRST_DI> and the next (DI_7/DI_8 on B1); the input mode is one setting for all inputs (set above). */
  for (uint8_t ch = 0U; ch < APP_PULSE_CHANNELS; ch++) {
    const powerlytics_point_cfg_t *pp = find_channel_point_any("DI_", (BOARD_PULSE_FIRST_DI - 1U) + ch);
    if (pp && pp->enabled && pp->kind == POWERLYTICS_POINT_COUNTER) app_pulse_configure(ch, pp->debounce_ms, pp->filter_ns, pp->edge);
  }

  print("[ENGINE] config applied points=%u slaves=%u telemetry=%lu ms sample=%lu ms\r\n",
        s_cfg.point_count,
        s_cfg.slave_count,
        (unsigned long)s_cfg.telemetry_interval_ms,
        (unsigned long)s_cfg.sample_interval_ms);
}

/* Writes the relay states the rules want. The driver refuses a change inside its chatter guard, so a wanted
 * state stays pending and is tried again on the next tick until it is accepted. */
static void act_service(void)
{
  uint8_t count = app_relay_count();
  for (uint8_t i = 0U; i < count && i < APP_ACT_MAX_RELAYS; i++) {
    uint8_t state;
    if (!app_act_next(&s_act, i, &state)) continue;
    char key[8];
    snprintf(key, sizeof(key), "RO_%u", (unsigned)(i + 1U));
    const char *reason = NULL;
    if (app_relay_command(key, state, &reason) != 0U) {
      app_act_done(&s_act, i);
    } else if (reason && strcmp(reason, "min_switch_interval") != 0) {
      /* A refusal that will not change (unknown port, driver failure): do not retry forever. */
      print("[RULE][ERR] %s write %u refused: %s\r\n", key, (unsigned)state, reason);
      app_act_done(&s_act, i);
    }
  }
}

/* 1 when an outside command (the platform) may set this relay. A relay held by a rule in alarm refuses the
 * opposite state, with the reason "rule_active"; the held state itself is accepted. */
uint8_t points_engine_relay_command_allowed(const char *port_key, uint8_t requested)
{
  if (!port_key || strncmp(port_key, "RO_", 3U) != 0 || port_key[3] < '1' || port_key[3] > '8' || port_key[4] != '\0') return 1U;
  return app_act_command_allowed(&s_act, (uint8_t)(port_key[3] - '1'), requested);
}

void points_engine_sample_due(void)
{
  service_pending_di_edges();
  act_service();
  mbw_service();

  if (!s_cfg_valid) return;

  uint32_t now = HAL_GetTick();

  if (app_adc_timed_sampler_is_running()) {
    (void)sample_ai_pending();
    flush_di_events();
    poll_one_modbus_due(now);
    return;
  }

  uint32_t interval = points_engine_get_sample_interval_ms();
  if ((int32_t)(now - s_next_sample_ms) < 0) return;
  s_next_sample_ms = now + interval;

  sample_ai_once_blocking();
  flush_di_events();
  poll_one_modbus_due(now);
}

void points_engine_flush_events(void)
{
  if (!s_cfg_valid) return;
  flush_di_events();
}

static void process_di_edge(uint16_t gpio_pin)
{
  uint8_t d[8] = {0};
  app_di_read_all(d);
  uint32_t now = HAL_GetTick();
  int8_t edge_index = app_di_index_from_gpio_pin(gpio_pin);

  if (edge_index < 0 || (uint8_t)edge_index >= ENGINE_DI_CHANNELS) return;

  for (uint8_t i = 0U; i < ENGINE_DI_CHANNELS; i++) {
    if (i != (uint8_t)edge_index) continue;

    powerlytics_point_cfg_t tmp;
    const powerlytics_point_cfg_t *p = point_or_default("DI_", i, POWERLYTICS_POINT_DIGITAL, &tmp);
    if (!p || p->kind != POWERLYTICS_POINT_DIGITAL) return;

    uint8_t current = p->active_high ? d[i] : !d[i];
    digital_runtime_t *rt = &s_di[i];
    if (!rt->seeded) {
      rt->present = 1U;
      rt->last = current;
      rt->seeded = 1U;
      rt->last_edge_ms = now;
      return;
    }

    if (current == rt->last) return;

    uint8_t previous = rt->last;
    rt->transitions++;
    if (previous) rt->on_duration_ms += now - rt->last_edge_ms;
    rt->last_edge_ms = now;
    rt->last = current;

    uint8_t rule_count = di_event_rule_count(p);
    for (uint8_t r = 0U; r < rule_count; r++) {
      powerlytics_rule_cfg_t rule;
      if (!di_event_rule_at(p, r, &rule)) continue;
      if (rule.type == POWERLYTICS_RULE_RISING_EDGE && previous == 0U && current == 1U) {
        s_di_event_previous[i][r] = previous;
        s_di_event_current[i][r] = current;
        s_di_event_pending[i][r] = 1U;
      } else if (rule.type == POWERLYTICS_RULE_FALLING_EDGE && previous == 1U && current == 0U) {
        s_di_event_previous[i][r] = previous;
        s_di_event_current[i][r] = current;
        s_di_event_pending[i][r] = 1U;
      }
    }
    return;
  }
}

void points_engine_di_edge_isr(uint16_t gpio_pin)
{
  int8_t edge_index = app_di_index_from_gpio_pin(gpio_pin);
  if (edge_index < 0 || (uint8_t)edge_index >= ENGINE_DI_CHANNELS) return;

  /* Keep EXTI work bounded. Debounce and rule processing run in ModbusTask. */
  app_board_input_irq_mask(gpio_pin);
  s_di_irq_tick[(uint8_t)edge_index] = HAL_GetTick();
  s_di_irq_pending_mask |= gpio_pin;
}

/*
 * The reported state of an input only changes when an edge was handled, so an edge that was missed (inputs already
 * closed or open while the unit was powering up, or one lost in a race) left a wrong state for good. Every
 * DI_RESYNC_MS each input that has no edge waiting is compared with its live level; a difference seen twice in a
 * row, at least the debounce time apart, is handled like an edge (it raises the same events).
 */
#define DI_RESYNC_MS 100UL
static uint32_t s_di_resync_next_ms;
static uint32_t s_di_mismatch_since_ms[ENGINE_MAX_DI_CHANNELS];
static uint8_t  s_di_mismatch[ENGINE_MAX_DI_CHANNELS];

static void di_resync(uint32_t now)
{
  if ((int32_t)(now - s_di_resync_next_ms) < 0) return;
  s_di_resync_next_ms = now + DI_RESYNC_MS;

  uint8_t d[8] = {0};
  app_di_read_all(d);
  for (uint8_t i = 0U; i < ENGINE_DI_CHANNELS; i++) {
    uint16_t pin = app_di_gpio_pin_from_index(i);
    powerlytics_point_cfg_t tmp;
    const powerlytics_point_cfg_t *p = point_or_default("DI_", i, POWERLYTICS_POINT_DIGITAL, &tmp);
    if (pin == 0U || !p || p->kind != POWERLYTICS_POINT_DIGITAL || !s_di[i].seeded) { s_di_mismatch[i] = 0U; continue; }
    if ((s_di_irq_pending_mask & pin) != 0U) { s_di_mismatch[i] = 0U; continue; }   /* an edge is on its way */
    uint8_t current = p->active_high ? d[i] : !d[i];
    if (current == s_di[i].last) { s_di_mismatch[i] = 0U; continue; }
    if (!s_di_mismatch[i]) { s_di_mismatch[i] = 1U; s_di_mismatch_since_ms[i] = now; continue; }
    if ((uint32_t)(now - s_di_mismatch_since_ms[i]) < p->debounce_ms) continue;
    s_di_mismatch[i] = 0U;
    process_di_edge(pin);
  }
}

static void service_pending_di_edges(void)
{
  uint32_t now = HAL_GetTick();

  for (uint8_t bit = 0U; bit < 16U; bit++) {
    uint16_t gpio_pin = (uint16_t)(1UL << bit);
    int8_t edge_index = app_di_index_from_gpio_pin(gpio_pin);
    if (edge_index < 0 || (uint8_t)edge_index >= ENGINE_DI_CHANNELS) continue;

    uint8_t i = (uint8_t)edge_index;
    uint8_t ready = 0U;
    powerlytics_point_cfg_t debounce_tmp;
    const powerlytics_point_cfg_t *point = point_or_default("DI_", i, POWERLYTICS_POINT_DIGITAL, &debounce_tmp);
    uint32_t debounce_ms = point ? point->debounce_ms : ENGINE_DI_DEBOUNCE_MS;

    uint32_t primask = critical_enter();
    if ((s_di_irq_pending_mask & gpio_pin) != 0U &&
        (uint32_t)(now - s_di_irq_tick[i]) >= debounce_ms) {
      s_di_irq_pending_mask &= (uint16_t)~gpio_pin;
      ready = 1U;
    }
    critical_exit(primask);

    if (!ready) continue;

    /* Discard the bounce accumulated while masked and accept the next edge BEFORE the level is read: an edge that
     * arrives after the read is then kept as pending and handled next time, instead of being wiped by the clear. */
    app_board_input_irq_rearm(gpio_pin);
    process_di_edge(gpio_pin);
  }

  di_resync(now);
}

static void append_analog_reading(char *json, int max, int *idx, const analog_runtime_t *a)
{
  float avg = (a && a->samples) ? (float)(a->sum / (double)a->samples) : 0.0f;
  jb_append(json, max, idx, "{\"last\":"); append_float(json, max, idx, a ? a->last : 0.0f);
  jb_append(json, max, idx, ",\"min\":"); append_float(json, max, idx, (a && a->samples) ? a->min : 0.0f);
  jb_append(json, max, idx, ",\"max\":"); append_float(json, max, idx, (a && a->samples) ? a->max : 0.0f);
  jb_append(json, max, idx, ",\"avg\":"); append_float(json, max, idx, avg);
  jb_append(json, max, idx, ",\"minTs\":\"%s\",\"maxTs\":\"%s\"}",
            (a && a->min_ts[0]) ? a->min_ts : "",
            (a && a->max_ts[0]) ? a->max_ts : "");
}

const char *points_engine_build_telemetry(void)
{
  if (!points_engine_has_valid_config()) return NULL;

  char ts[40];
  rtc_get_datetime_strings(ts, sizeof(ts));

  uint32_t primask = critical_enter();
  uint32_t seq = s_next_telemetry_seq++;
  s_last_built_seq = seq;
  s_last_built_valid = 1U;
  int idx = 0;
  uint8_t first = 1U;

  jb_append(s_telemetry_json, ENGINE_JSON_MAX, &idx,
            "{\"v\":1,\"type\":\"telemetry\",\"imei\":\"%s\",\"configId\":\"%s\","
            "\"configHash\":\"%.16s\",\"bootId\":\"%s\",\"seq\":%lu,\"ts\":\"%s\",\"values\":{",
            s_cfg.imei,
            s_cfg.config_id,
            s_cfg.hash,   /* first 16 hex of the applied config's hash: which config produced this */
            app_boot_id,  /* lets the platform drop an older redelivery from the same boot (FH-004) */
            (unsigned long)seq,
            ts);

  for (uint8_t i = 0U; i < ENGINE_DI_CHANNELS; i++) {
    powerlytics_point_cfg_t tmp;
    const powerlytics_point_cfg_t *p = point_or_default("DI_", i, POWERLYTICS_POINT_DIGITAL, &tmp);
    if (!p || p->kind != POWERLYTICS_POINT_DIGITAL) continue;
    if (!first) jb_append(s_telemetry_json, ENGINE_JSON_MAX, &idx, ",");
    first = 0U;
    jb_append(s_telemetry_json, ENGINE_JSON_MAX, &idx,
              "\"%s\":{\"last\":%u,\"transitions\":%lu,\"onDurationMs\":%lu}",
              p->key,
              s_di[i].last ? 1U : 0U,
              (unsigned long)s_di[i].transitions,
              (unsigned long)(s_di[i].on_duration_ms + (s_di[i].last ? (HAL_GetTick() - s_di[i].last_edge_ms) : 0U)));
    s_di[i].transitions = 0U;
    s_di[i].on_duration_ms = 0U;
    s_di[i].last_edge_ms = HAL_GetTick();
  }

  /* DI_7 / DI_8 are the pulse inputs P1 / P2. Reported only when the configuration has the point. A counter reports the
   * running total (survives reboot), the same number as "last", and the pulses since the previous report. */
  for (uint8_t ch = 0U; ch < APP_PULSE_CHANNELS; ch++) {
    const powerlytics_point_cfg_t *p = find_channel_point_any("DI_", (BOARD_PULSE_FIRST_DI - 1U) + ch);
    if (!p || !p->enabled) continue;
    if (p->kind == POWERLYTICS_POINT_COUNTER) {
      uint32_t total = app_pulse_count(ch);
      uint32_t delta = app_pulse_delta_take(ch);
      if (!first) jb_append(s_telemetry_json, ENGINE_JSON_MAX, &idx, ",");
      first = 0U;
      jb_append(s_telemetry_json, ENGINE_JSON_MAX, &idx, "\"%s\":{\"last\":%lu,\"count\":%lu,\"delta\":%lu}",
                p->key, (unsigned long)total, (unsigned long)total, (unsigned long)delta);
    } else if (p->kind == POWERLYTICS_POINT_DIGITAL) {
      uint8_t on = app_pulse_input_active(ch);
      if (!first) jb_append(s_telemetry_json, ENGINE_JSON_MAX, &idx, ",");
      first = 0U;
      jb_append(s_telemetry_json, ENGINE_JSON_MAX, &idx, "\"%s\":{\"last\":%u,\"transitions\":0,\"onDurationMs\":0}",
                p->key, (unsigned)(p->active_high ? on : !on));
    }
  }

  for (uint8_t i = 0U; i < ENGINE_AI_CHANNELS; i++) {
    app_watchdog_force_refresh();
    powerlytics_point_cfg_t tmp;
    const powerlytics_point_cfg_t *p = point_or_default("AI_", i, POWERLYTICS_POINT_ANALOG, &tmp);
    if (!p || p->kind != POWERLYTICS_POINT_ANALOG) continue;
    if (!first) jb_append(s_telemetry_json, ENGINE_JSON_MAX, &idx, ",");
    first = 0U;
    jb_append(s_telemetry_json, ENGINE_JSON_MAX, &idx, "\"%s\":", p->key);
    append_analog_reading(s_telemetry_json, ENGINE_JSON_MAX, &idx, &s_ai[i]);
    analog_reset_interval(&s_ai[i]);
  }

  for (uint8_t i = 0U; i < ENGINE_RELAY_CHANNELS; i++) {
    /* Relay outputs are reported even when their point is disabled: a
     * relay can still be switched while "inactive", and this report is how
     * the platform learns the real output state (after a reboot the relays
     * come up OFF while the platform still holds the last acked state). The
     * platform never gates relay reports by port status. */
    powerlytics_point_cfg_t tmp;
    const powerlytics_point_cfg_t *p = find_channel_point_any("RO_", i);
    if (!p) {
      make_default_point(&tmp, "RO_", i, POWERLYTICS_POINT_RELAY);
      p = &tmp;
    }
    if (p->kind != POWERLYTICS_POINT_RELAY) continue;
    if (!first) jb_append(s_telemetry_json, ENGINE_JSON_MAX, &idx, ",");
    first = 0U;
    uint8_t relay_on = app_relay_state_by_key(p->key) ? 1U : 0U;
    if (i < 8U) {
      s_reported_relays = (uint8_t)((s_reported_relays & ~(1U << i)) | (relay_on << i));
      s_reported_relays_valid = 1U;
    }
    jb_append(s_telemetry_json, ENGINE_JSON_MAX, &idx, "\"%s\":{\"last\":%u}",
              p->key, relay_on);
  }

  if (s_cfg.slave_count > 0U) {
    if (!first) jb_append(s_telemetry_json, ENGINE_JSON_MAX, &idx, ",");
    first = 0U;
    jb_append(s_telemetry_json, ENGINE_JSON_MAX, &idx, "\"MI_1\":[");
    for (uint8_t si = 0U; si < s_cfg.slave_count; si++) {
      app_watchdog_force_refresh();
      const mb_slave_cfg_t *sc = &s_cfg.slaves[si];
      if (si > 0U) jb_append(s_telemetry_json, ENGINE_JSON_MAX, &idx, ",");
      jb_append(s_telemetry_json, ENGINE_JSON_MAX, &idx, "{\"slaveId\":\"%s\",\"registers\":[", sc->unique_slave_id);
      uint8_t reg_first = 1U;
      for (uint8_t ri = 0U; ri < sc->read_count; ri++) {
        app_watchdog_force_refresh();
        const mb_read_item_t *rc = &sc->reads[ri];
        modbus_read_runtime_t *rt = &s_mi[si][ri];
        if (!rt->present) continue;
        if (!reg_first) jb_append(s_telemetry_json, ENGINE_JSON_MAX, &idx, ",");
        reg_first = 0U;
        jb_append(s_telemetry_json, ENGINE_JSON_MAX, &idx, "{\"readId\":\"%s\",", rc->read_id);
        if (rc->kind == POWERLYTICS_MODBUS_KIND_ANALOG) {
          jb_append(s_telemetry_json, ENGINE_JSON_MAX, &idx, "\"last\":"); append_float(s_telemetry_json, ENGINE_JSON_MAX, &idx, rt->last);
          jb_append(s_telemetry_json, ENGINE_JSON_MAX, &idx, ",\"min\":"); append_float(s_telemetry_json, ENGINE_JSON_MAX, &idx, rt->analog.samples ? rt->analog.min : rt->last);
          jb_append(s_telemetry_json, ENGINE_JSON_MAX, &idx, ",\"max\":"); append_float(s_telemetry_json, ENGINE_JSON_MAX, &idx, rt->analog.samples ? rt->analog.max : rt->last);
          jb_append(s_telemetry_json, ENGINE_JSON_MAX, &idx, ",\"avg\":"); append_float(s_telemetry_json, ENGINE_JSON_MAX, &idx, rt->analog.samples ? (float)(rt->analog.sum / (double)rt->analog.samples) : rt->last);
          jb_append(s_telemetry_json, ENGINE_JSON_MAX, &idx, ",\"minTs\":\"%s\",\"maxTs\":\"%s\"}", rt->analog.min_ts, rt->analog.max_ts);
          analog_reset_interval(&rt->analog);
        } else if (rc->kind == POWERLYTICS_MODBUS_KIND_COUNTER) {
          uint32_t current = rt->counter_last;
          uint32_t delta = points_counter_delta(rt->counter_baseline, current, 0xFFFFFFFFUL);
          rt->counter_baseline = current;
          jb_append(s_telemetry_json, ENGINE_JSON_MAX, &idx,
                    "\"last\":%lu,\"count\":%lu,\"delta\":%lu}",
                    (unsigned long)current, (unsigned long)delta, (unsigned long)delta);
        } else if (rc->kind == POWERLYTICS_MODBUS_KIND_DIGITAL) {
          jb_append(s_telemetry_json, ENGINE_JSON_MAX, &idx,
                    "\"last\":%u,\"transitions\":%lu,\"onDurationMs\":%lu}",
                    (rt->last != 0.0f) ? 1U : 0U,
                    (unsigned long)rt->transitions,
                    (unsigned long)rt->on_duration_ms);
          rt->transitions = 0U;
          rt->on_duration_ms = 0U;
        } else {
          jb_append(s_telemetry_json, ENGINE_JSON_MAX, &idx,
                    "\"last\":%lu}",
                    (unsigned long)rt->raw_last);
        }
      }
      jb_append(s_telemetry_json, ENGINE_JSON_MAX, &idx, "]}");
    }
    jb_append(s_telemetry_json, ENGINE_JSON_MAX, &idx, "]");
  }

  jb_append(s_telemetry_json, ENGINE_JSON_MAX, &idx, "}}");
  if (idx >= (int)ENGINE_JSON_MAX) {
    s_telemetry_json[ENGINE_JSON_MAX - 1U] = '\0';
    critical_exit(primask);
    app_log_critical(APP_LOG_ERROR, "PAYLOAD", "TELEMETRY_JSON_OVERFLOW",
                     "telemetry JSON exceeded engine buffer", ENGINE_JSON_MAX, 0, "CONFIG_REDUCE_POINTS");
    return NULL;
  }

  s_telemetry_json[idx] = '\0';
  s_events_this_interval = 0U;
  critical_exit(primask);
  app_watchdog_force_refresh();
  seq_store();

  print("[PAYLOAD] telemetry built len=%lu config=%s seq=%lu\r\n",
        (unsigned long)strlen(s_telemetry_json),
        s_cfg.config_id,
        (unsigned long)seq);
  return s_telemetry_json;
}

uint8_t points_engine_pop_event(char *payload, size_t payload_size)
{
  points_engine_flush_events();

  if (!payload || payload_size == 0U || s_event_r == s_event_w) return 0U;

  uint32_t primask = critical_enter();
  snprintf(payload, payload_size, "%s", s_event_queue[s_event_r]);
  s_event_r = (uint8_t)((s_event_r + 1U) % ENGINE_EVENT_QUEUE);
  critical_exit(primask);
  return 1U;
}

/* Puts back the event popped last when it could not be published, so a dropped connection does not lose it. Only if its
 * slot was not reused in the meantime (the queue was full again): then it is counted as dropped, like any other overflow. */
void points_engine_unpop_event(void)
{
  uint32_t primask = critical_enter();
  uint8_t previous = (uint8_t)((s_event_r + ENGINE_EVENT_QUEUE - 1U) % ENGINE_EVENT_QUEUE);
  if (previous != s_event_w) {
    s_event_r = previous;
  } else {
    s_events_dropped++;
  }
  critical_exit(primask);
}

const char *points_engine_get_device_id(void)
{
  return (s_cfg_valid && s_cfg.device_id[0]) ? s_cfg.device_id : "unknown_device";
}

const char *points_engine_get_config_id(void)
{
  return (s_cfg_valid && s_cfg.config_id[0]) ? s_cfg.config_id : "unknown_config";
}

const char *points_engine_get_config_hash(void)
{
  return (s_cfg_valid && s_cfg.hash[0]) ? s_cfg.hash : "";
}

const char *points_engine_get_api_key(void)
{
  return (s_cfg_valid && s_cfg.api_key[0]) ? s_cfg.api_key : "";
}

uint8_t points_engine_has_valid_config(void)
{
  return (s_cfg_valid && cfg_string_valid(s_cfg.device_id) &&
          cfg_string_valid(s_cfg.config_id) && cfg_string_valid(s_cfg.api_key)) ? 1U : 0U;
}

uint32_t points_engine_get_telemetry_interval_ms(void)
{
  uint32_t interval = s_cfg_valid ? s_cfg.telemetry_interval_ms : MODBUS_DEFAULT_TELEMETRY_INTERVAL_MS;
  if (interval < MODBUS_MIN_TELEMETRY_INTERVAL_MS) return MODBUS_DEFAULT_TELEMETRY_INTERVAL_MS;
  if (interval > MODBUS_MAX_TELEMETRY_INTERVAL_MS) return MODBUS_MAX_TELEMETRY_INTERVAL_MS;
  return interval;
}

uint32_t points_engine_get_sample_interval_ms(void)
{
  uint32_t interval = s_cfg_valid ? s_cfg.sample_interval_ms : POWERLYTICS_DEFAULT_SAMPLE_INTERVAL_MS;
  if (interval < POWERLYTICS_MIN_SAMPLE_INTERVAL_MS) return POWERLYTICS_DEFAULT_SAMPLE_INTERVAL_MS;
  if (interval > POWERLYTICS_MAX_SAMPLE_INTERVAL_MS) return POWERLYTICS_MAX_SAMPLE_INTERVAL_MS;
  return interval;
}
