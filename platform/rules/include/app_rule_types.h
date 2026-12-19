#ifndef APP_RULE_TYPES_H
#define APP_RULE_TYPES_H

/* One alarm rule as configured by the cloud: what the rule engine (app_rule_eval, app_rule_action) evaluates.
 * Shared by every profile that has rules; the points profile stores it inside its point and read configuration,
 * so the layout is part of the stored configuration and may not change (see the size check below).
 * The names keep their historical POWERLYTICS_ prefix: renaming them would touch every stored-config user. */

#include <stdint.h>

#define POWERLYTICS_MAX_CONTEXT_KEYS  2u

#define POWERLYTICS_CONTEXT_KEY_LEN   24u

typedef enum {
  POWERLYTICS_RULE_NONE = 0,
  POWERLYTICS_RULE_RISING_EDGE,
  POWERLYTICS_RULE_FALLING_EDGE,
  POWERLYTICS_RULE_THRESHOLD_HIGH,
  POWERLYTICS_RULE_THRESHOLD_LOW,
  POWERLYTICS_RULE_OUT_OF_RANGE,
  POWERLYTICS_RULE_IN_RANGE,
} powerlytics_rule_type_t;

typedef enum {
  POWERLYTICS_SEVERITY_INFO = 0,
  POWERLYTICS_SEVERITY_WARNING,
  POWERLYTICS_SEVERITY_CRITICAL,
} powerlytics_severity_t;

typedef enum {
  POWERLYTICS_LATCH_NONE = 0,
  POWERLYTICS_LATCH_UNTIL_NORMAL,
  POWERLYTICS_LATCH_UNTIL_RESET,
} powerlytics_latch_mode_t;

typedef struct {
  uint8_t  type;
  uint8_t  enabled;
  uint8_t  severity;
  uint8_t  latch_mode;
  uint32_t debounce_ms;
  uint32_t duration_ms;
  uint32_t recovery_duration_ms;
  float    high;
  float    low;
  float    hysteresis;
  uint8_t  context_count;
  char     context_keys[POWERLYTICS_MAX_CONTEXT_KEYS][POWERLYTICS_CONTEXT_KEY_LEN];
  /* Local action (FH-018, firmware 1.0.19), packed into ONE byte that sits in the struct's end padding, so
   * sizeof(powerlytics_rule_cfg_t) and with it every configuration already stored in flash stay valid across the
   * update (the stored config is a raw struct whose length is checked on load). 0 = no action. A stored config
   * written before 1.0.19 has zero there. Bits 0-3 relay (1..8 = RO_n, 15 = named badly), bit 4 state while the
   * alarm is active, bit 5 has a restore state, bit 6 the restore state. */
  uint8_t  act;
} powerlytics_rule_cfg_t;

#define POWERLYTICS_ACT_INVALID        0x0Fu
#define POWERLYTICS_ACT_RELAY(r)       ((uint8_t)((r)->act & 0x0Fu))
#define POWERLYTICS_ACT_RAISE(r)       ((uint8_t)(((r)->act >> 4) & 1u))
#define POWERLYTICS_ACT_HAS_CLEAR(r)   ((uint8_t)(((r)->act >> 5) & 1u))
#define POWERLYTICS_ACT_CLEAR(r)       ((uint8_t)(((r)->act >> 6) & 1u))
#define POWERLYTICS_ACT_PACK(relay, raise, has_clear, clear) \
  ((uint8_t)(((relay) & 0x0Fu) | (((raise) & 1u) << 4) | (((has_clear) & 1u) << 5) | (((clear) & 1u) << 6)))

/* Configurations stored in flash by earlier firmware must keep loading: the rule struct may not grow. */
_Static_assert(sizeof(powerlytics_rule_cfg_t) == 80u, "powerlytics_rule_cfg_t changed size: stored configs would be refused on load");

#endif /* APP_RULE_TYPES_H */
