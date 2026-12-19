#ifndef APP_PULSE_H
#define APP_PULSE_H

#include <stdint.h>
#include "stm32f4xx_hal.h"
#include "w25q16.h"

/*
 * Pulse counters P1 / P2 (B1-V4-C).
 *   P1 = PE5 (EXTI5)   via 6N137 optocoupler, MCU level is the optocoupler output.
 *   P2 = PE11 (EXTI11) same circuit. Its optocoupler output is wired onto the DI_2
 *                      pin (bench rework, 2026-12-12) with DI_2's own optocoupler
 *                      disconnected; on the original board it arrives on PB9.
 * Only these two count pulses. DI_2 has no input of its own any more.
 *
 * Input mode (one DRY/WET slide switch for the whole device, firmware cannot
 * read it, so it is a setting that must match the switch):
 *   WET  = voltage-driven input. Active (energised) = MCU pin HIGH on a pulse input.
 *   DRY  = dry contact to ground. Active (closed)   = MCU pin LOW  on a pulse input.
 * The mapping is derived from the schematic netlist and is verified on the
 * bench by the self-test (level_idle / level_active below).
 */
#define APP_PULSE_CHANNELS   2U
#define APP_PULSE2_GPIO_PORT GPIOE
#define APP_PULSE2_GPIO_PIN  GPIO_PIN_11

#define APP_INPUT_MODE_WET   0U   /* default: matches behaviour before this setting existed */
#define APP_INPUT_MODE_DRY   1U

#define APP_PULSE_EDGE_ACTIVATE   0U  /* count when the input becomes active (default) */
#define APP_PULSE_EDGE_RELEASE    1U
#define APP_PULSE_EDGE_BOTH       2U

/* Live state. Readable over SWD at the address in the map file (g_app_pulse). */
typedef struct {
  uint32_t magic;                              /* 0x50554C53 */
  volatile uint32_t count[APP_PULSE_CHANNELS];         /* accepted pulses since boot / last reset */
  volatile uint32_t raw_edges[APP_PULSE_CHANNELS];     /* every edge seen */
  volatile uint32_t rejected[APP_PULSE_CHANNELS];      /* settled changes that were not counted (e.g. the release) */
  volatile uint32_t last_accept_us[APP_PULSE_CHANNELS];   /* time of the last counted pulse */
  volatile uint32_t pin_level[APP_PULSE_CHANNELS];     /* last MCU pin level seen in the ISR */
  uint32_t debounce_us[APP_PULSE_CHANNELS];            /* quiet time required before an edge is counted */
  uint32_t count_edge[APP_PULSE_CHANNELS];
  volatile uint32_t input_mode;                        /* APP_INPUT_MODE_* */

  /* Relay loopback self-test (relay C -> G, relay NO -> P1). Host writes the
   * parameters, then test_cmd = 1. Results are left here for the host to read. */
  volatile uint32_t test_cmd;                  /* host writes 1 to start */
  uint32_t test_channel;                       /* 0 = P1, 1 = P2 */
  uint32_t test_relay;                         /* 0 = RO_1, 1 = RO_2 */
  uint32_t test_toggles;                       /* number of close/open cycles */
  uint32_t test_period_ms;                     /* one full close+open cycle */
  volatile uint32_t test_state;                /* 0 idle, 1 running, 2 done */
  volatile uint32_t test_done_toggles;
  volatile uint32_t test_count_start;
  volatile uint32_t test_count_end;
  volatile uint32_t test_edges_start;
  volatile uint32_t test_edges_end;
  volatile uint32_t test_level_idle;           /* pin level with relay open */
  volatile uint32_t test_level_active;         /* pin level with relay closed */
  volatile uint32_t test_elapsed_ms;

  /* Bounce measurement (a burst = edges separated by less than 50 ms). The
   * two timestamps are DWT cycle counts, so differences stay right across the wrap. */
  volatile uint32_t last_edge_cyc[APP_PULSE_CHANNELS];
  volatile uint32_t burst_start_cyc[APP_PULSE_CHANNELS];
  volatile uint32_t burst_edges[APP_PULSE_CHANNELS];
  volatile uint32_t burst_max_us[APP_PULSE_CHANNELS];     /* longest burst seen */
  volatile uint32_t burst_max_edges[APP_PULSE_CHANNELS];  /* most edges in one burst */
  volatile uint32_t stable_level[APP_PULSE_CHANNELS];     /* debounced pin level */
  volatile uint32_t pending[APP_PULSE_CHANNELS];          /* edge seen, waiting for the line to settle */
  volatile uint32_t persist_seq;     /* newest saved record (0 = none) */
  volatile uint32_t persist_addr;    /* next record address */
  volatile uint32_t persist_state;   /* 1 = loaded, 2 = saved ok, 0xE1.. = errors: E1 no flash, E2 read, E3 erase, E4 write */
  volatile uint32_t persist_saves;   /* records written since boot */
  volatile uint32_t overrate[APP_PULSE_CHANNELS];  /* times the pin interrupt was paused because pulses came too fast */
  volatile uint32_t restored;        /* 1 = totals came back from backup SRAM after a restart */
  volatile uint32_t filter_ns[APP_PULSE_CHANNELS];         /* requested hardware filter, 0 = default */
  volatile uint32_t filter_actual_ns[APP_PULSE_CHANNELS];  /* filter the timer is really using */
} app_pulse_state_t;

extern app_pulse_state_t g_app_pulse;

void app_pulse_init(void);                       /* call first thing at boot: counting starts here */
void app_pulse_task_start(void);                 /* creates the self-test task */
void app_pulse_tick_1ms(void);                   /* call from the 1 ms tick: finishes debounce */
uint8_t app_pulse_edge_isr(uint16_t gpio_pin);   /* 1 if the pin belongs to a pulse input */
uint32_t app_pulse_count(uint8_t ch);
void app_pulse_reset(uint8_t ch);
void app_pulse_set(uint8_t ch, uint32_t value);
void app_pulse_set_input_mode(uint32_t mode);
uint32_t app_input_mode_get(void);

/* Applied from the configuration: counting edge (0 = count when the input becomes active, 1 = when it is released,
 * 2 = both) and the filter. filter_ns selects the hardware glitch filter: the shortest timer setting that
 * rejects at least that long, up to the timer's limit. Otherwise debounce_ms applies; both zero = shortest filter. */
void app_pulse_configure(uint8_t ch, uint32_t debounce_ms, uint32_t filter_ns, uint8_t edge);
/* Pulses counted since the previous call (32-bit wrap safe). The report's "delta". */
uint32_t app_pulse_delta_take(uint8_t ch);
/* The debounced input state as a plain digital input: 1 = active (contact closed / voltage present), mode aware. */
uint8_t app_pulse_input_active(uint8_t ch);

/* The totals survive a reboot and an update: kept in two 4 KB slots of the external flash, written at most every
 * 10 s and only when they changed (append-only log, so a power cut keeps the last good record). */
void app_pulse_set_flash(W25Q_Handle *flash);
void app_pulse_load(void);
void app_pulse_persist_service(uint32_t now_ms);
/* Set a total (command from the platform: reset to 0 or set to a meter reading). Saved at the next service pass. */
void app_pulse_set_total(uint8_t ch, uint32_t value);

#endif
