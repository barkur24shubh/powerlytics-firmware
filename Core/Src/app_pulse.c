#include "app_pulse.h"
#include "app_board_io.h"
#include "app_identity_core.h"
#include <stddef.h>
#include <string.h>
#include "cmsis_os2.h"
#include "board_profile.h"


#define PULSE_DEFAULT_DEBOUNCE_US 5000UL
#define PULSE_BURST_GAP_US        50000UL

typedef struct {
  GPIO_TypeDef *port;
  uint16_t pin;
} pulse_pin_t;

static const pulse_pin_t s_pins[APP_PULSE_CHANNELS] = {
  {GPIOE, GPIO_PIN_5},   /* P1 */
  {GPIOB, GPIO_PIN_9},   /* P2 */
};

app_pulse_state_t g_app_pulse;

static uint32_t now_us(void)
{
  return DWT->CYCCNT / (SystemCoreClock / 1000000UL);
}

/* MCU pin level that means "the input is active" for a pulse channel. */
static uint32_t active_level(void)
{
  return (g_app_pulse.input_mode == APP_INPUT_MODE_DRY) ? 0U : 1U;
}

void app_pulse_init(void)
{
  GPIO_InitTypeDef gi = {0};

  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->CYCCNT = 0U;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

  g_app_pulse.magic = 0x50554C53UL;
  g_app_pulse.input_mode = APP_INPUT_MODE_WET;
  for (uint8_t i = 0U; i < APP_PULSE_CHANNELS; i++) {
    g_app_pulse.debounce_us[i] = PULSE_DEFAULT_DEBOUNCE_US;
    g_app_pulse.count_edge[i] = APP_PULSE_EDGE_ACTIVATE;
  }

  __HAL_RCC_GPIOE_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();
  gi.Mode = GPIO_MODE_IT_RISING_FALLING;
  gi.Pull = GPIO_NOPULL;   /* external 4.7k pull-up to 3V3_ISO on the optocoupler output */
  for (uint8_t i = 0U; i < APP_PULSE_CHANNELS; i++) {
    gi.Pin = s_pins[i].pin;
    HAL_GPIO_Init(s_pins[i].port, &gi);
    g_app_pulse.pin_level[i] = (HAL_GPIO_ReadPin(s_pins[i].port, s_pins[i].pin) == GPIO_PIN_SET) ? 1U : 0U;
    g_app_pulse.stable_level[i] = g_app_pulse.pin_level[i];
  }
  HAL_NVIC_SetPriority(EXTI9_5_IRQn, 6, 0);
  HAL_NVIC_EnableIRQ(EXTI9_5_IRQn);
}

uint8_t app_pulse_edge_isr(uint16_t gpio_pin)
{
  for (uint8_t ch = 0U; ch < APP_PULSE_CHANNELS; ch++) {
    if (s_pins[ch].pin != gpio_pin) continue;

    uint32_t level = (HAL_GPIO_ReadPin(s_pins[ch].port, s_pins[ch].pin) == GPIO_PIN_SET) ? 1U : 0U;
    uint32_t t = now_us();

    g_app_pulse.pin_level[ch] = level;
    g_app_pulse.raw_edges[ch]++;

    /* Quiet-time filter: an edge counts only if the line was quiet for
     * debounce_us before it. Contact bounce keeps extending the window. */
    uint32_t gap = (uint32_t)(t - g_app_pulse.last_edge_us[ch]);
    g_app_pulse.last_edge_us[ch] = t;
    if (gap >= PULSE_BURST_GAP_US) {
      g_app_pulse.burst_start_us[ch] = t;
      g_app_pulse.burst_edges[ch] = 0U;
    }
    g_app_pulse.burst_edges[ch]++;
    {
      uint32_t dur = (uint32_t)(t - g_app_pulse.burst_start_us[ch]);
      if (dur > g_app_pulse.burst_max_us[ch]) g_app_pulse.burst_max_us[ch] = dur;
      if (g_app_pulse.burst_edges[ch] > g_app_pulse.burst_max_edges[ch]) {
        g_app_pulse.burst_max_edges[ch] = g_app_pulse.burst_edges[ch];
      }
    }

    g_app_pulse.pending[ch] = 1U;
    return 1U;
  }
  return 0U;
}


/* Debounce: a change counts only after the line has been quiet for debounce_us. */
void app_pulse_tick_1ms(void)
{
  for (uint8_t ch = 0U; ch < APP_PULSE_CHANNELS; ch++) {
    if (!g_app_pulse.pending[ch]) continue;
    uint32_t t = now_us();
    if ((uint32_t)(t - g_app_pulse.last_edge_us[ch]) < g_app_pulse.debounce_us[ch]) continue;

    g_app_pulse.pending[ch] = 0U;
    uint32_t level = (HAL_GPIO_ReadPin(s_pins[ch].port, s_pins[ch].pin) == GPIO_PIN_SET) ? 1U : 0U;
    if (level == g_app_pulse.stable_level[ch]) continue;      /* bounce that returned to the same level */
    g_app_pulse.stable_level[ch] = level;

    uint8_t activating = (level == active_level()) ? 1U : 0U;
    uint8_t wanted;
    switch (g_app_pulse.count_edge[ch]) {
      case APP_PULSE_EDGE_RELEASE: wanted = activating ? 0U : 1U; break;
      case APP_PULSE_EDGE_BOTH:    wanted = 1U; break;
      default:                     wanted = activating; break;
    }
    if (wanted) {
      g_app_pulse.last_accept_us[ch] = t;
      g_app_pulse.count[ch]++;   /* single 32-bit store; read from other contexts is atomic */
    } else {
      g_app_pulse.rejected[ch]++;
    }
  }
}

uint32_t app_pulse_count(uint8_t ch)
{
  return (ch < APP_PULSE_CHANNELS) ? g_app_pulse.count[ch] : 0U;
}

void app_pulse_reset(uint8_t ch)
{
  app_pulse_set(ch, 0U);
}

void app_pulse_set(uint8_t ch, uint32_t value)
{
  if (ch >= APP_PULSE_CHANNELS) return;
  __disable_irq();
  g_app_pulse.count[ch] = value;
  __enable_irq();
}

void app_pulse_set_input_mode(uint32_t mode)
{
  g_app_pulse.input_mode = (mode == APP_INPUT_MODE_DRY) ? APP_INPUT_MODE_DRY : APP_INPUT_MODE_WET;
}

uint32_t app_input_mode_get(void)
{
  return g_app_pulse.input_mode;
}

/* ---- relay loopback self-test, driven over SWD ---- */
static void pulse_test_run(void)
{
  app_pulse_state_t *s = &g_app_pulse;
  uint8_t ch = (s->test_channel < APP_PULSE_CHANNELS) ? (uint8_t)s->test_channel : 0U;
  uint32_t half = s->test_period_ms / 2U;
  uint32_t start = HAL_GetTick();

  if (half == 0U) half = 1U;
  s->test_state = 1U;
  s->test_done_toggles = 0U;
  s->burst_max_us[ch] = 0U;
  s->burst_max_edges[ch] = 0U;

  app_relay_test_write((uint8_t)s->test_relay, 0U);
  osDelay(300U);
  s->test_level_idle = (HAL_GPIO_ReadPin(s_pins[ch].port, s_pins[ch].pin) == GPIO_PIN_SET) ? 1U : 0U;
  s->test_count_start = s->count[ch];
  s->test_edges_start = s->raw_edges[ch];

  for (uint32_t i = 0U; i < s->test_toggles; i++) {
    app_relay_test_write((uint8_t)s->test_relay, 1U);
    if (i == 0U) {
      osDelay(half > 40U ? 40U : half);
      s->test_level_active = (HAL_GPIO_ReadPin(s_pins[ch].port, s_pins[ch].pin) == GPIO_PIN_SET) ? 1U : 0U;
      osDelay(half > 40U ? half - 40U : 0U);
    } else {
      osDelay(half);
    }
    app_relay_test_write((uint8_t)s->test_relay, 0U);
    osDelay(s->test_period_ms - half);
    s->test_done_toggles = i + 1U;
  }

  osDelay(300U);
  s->test_count_end = s->count[ch];
  s->test_edges_end = s->raw_edges[ch];
  s->test_elapsed_ms = HAL_GetTick() - start;
  s->test_state = 2U;
}

static void pulse_test_task(void *arg)
{
  (void)arg;
  for (;;) {
    osDelay(50U);
    app_pulse_persist_service(HAL_GetTick());   /* own task: the runtime loop can be busy with the modem for a minute */
    if (g_app_pulse.test_cmd == 1U) {
      g_app_pulse.test_cmd = 0U;
      pulse_test_run();
    }
  }
}

void app_pulse_task_start(void)
{
  static const osThreadAttr_t attr = {
    .name = "PulseTest",
    .stack_size = 2048U,
    .priority = (osPriority_t)osPriorityNormal,
  };
  (void)osThreadNew(pulse_test_task, NULL, &attr);
}

/* ---- configuration, report helpers ---- */
void app_pulse_configure(uint8_t ch, uint32_t debounce_ms, uint8_t edge)
{
  if (ch >= APP_PULSE_CHANNELS) return;
  if (debounce_ms > 10000UL) debounce_ms = 10000UL;
  g_app_pulse.debounce_us[ch] = debounce_ms * 1000UL;
  g_app_pulse.count_edge[ch] = (edge <= APP_PULSE_EDGE_BOTH) ? edge : APP_PULSE_EDGE_ACTIVATE;
}

static uint32_t s_delta_base[APP_PULSE_CHANNELS];

uint32_t app_pulse_delta_take(uint8_t ch)
{
  if (ch >= APP_PULSE_CHANNELS) return 0U;
  uint32_t now = g_app_pulse.count[ch];
  uint32_t d = now - s_delta_base[ch];
  s_delta_base[ch] = now;
  return d;
}

uint8_t app_pulse_input_active(uint8_t ch)
{
  if (ch >= APP_PULSE_CHANNELS) return 0U;
  return (g_app_pulse.stable_level[ch] == active_level()) ? 1U : 0U;
}

/* ---- persistence: two 4 KB slots, 16-byte records, newest valid record wins ---- */
#define PULSE_SLOT_A_ADDR   0x06E000UL
#define PULSE_SLOT_B_ADDR   0x06F000UL
#define PULSE_SLOT_SIZE     4096UL
#define PULSE_REC_SIZE      16UL
#define PULSE_SAVE_EVERY_MS 10000UL

typedef struct {
  uint32_t seq;                              /* 0 and 0xFFFFFFFF are never valid */
  uint32_t count[APP_PULSE_CHANNELS];
  uint32_t crc;                              /* over the 12 bytes before it */
} pulse_rec_t;

static W25Q_Handle *s_flash;
static uint32_t s_seq;
static uint32_t s_write_addr;                /* next free record, 0 = unknown (load first) */
static uint32_t s_cur_base = PULSE_SLOT_A_ADDR; /* the slot s_write_addr is in */
static uint32_t s_saved[APP_PULSE_CHANNELS];
static uint32_t s_last_save_ms;
static uint8_t  s_dirty;

void app_pulse_set_flash(W25Q_Handle *flash) { s_flash = flash; }

static uint8_t rec_valid(const pulse_rec_t *r)
{
  return (r->seq != 0U && r->seq != 0xFFFFFFFFUL && r->crc == app_id_crc32(r, offsetof(pulse_rec_t, crc))) ? 1U : 0U;
}

void app_pulse_load(void)
{
  if (!s_flash) { g_app_pulse.persist_state = 0xE1U; return; }
  uint32_t best_seq = 0U;
  uint32_t next = 0U;
  pulse_rec_t best = {0};
  static const uint32_t slots[2] = {PULSE_SLOT_A_ADDR, PULSE_SLOT_B_ADDR};

  for (uint8_t sl = 0U; sl < 2U; sl++) {
    for (uint32_t off = 0U; off < PULSE_SLOT_SIZE; off += PULSE_REC_SIZE) {
      pulse_rec_t r;
      if (!w25q_read(s_flash, slots[sl] + off, (uint8_t *)&r, sizeof(r))) { g_app_pulse.persist_state = 0xE2U; return; }
      if (r.seq == 0xFFFFFFFFUL) {                 /* erased: the first free record of this slot */
        break;
      }
      if (rec_valid(&r) && (best_seq == 0U || (int32_t)(r.seq - best_seq) > 0)) {
        best = r;
        best_seq = r.seq;
        next = slots[sl] + off + PULSE_REC_SIZE;
        s_cur_base = slots[sl];
      }
    }
  }
  if (best_seq != 0U) {
    s_seq = best_seq;
    for (uint8_t ch = 0U; ch < APP_PULSE_CHANNELS; ch++) {
      g_app_pulse.count[ch] = best.count[ch];
      s_saved[ch] = best.count[ch];
      s_delta_base[ch] = best.count[ch];
    }
    s_write_addr = next;
  } else {
    s_seq = 0U;
    s_write_addr = PULSE_SLOT_A_ADDR;
    s_cur_base = PULSE_SLOT_A_ADDR;
    /* a fresh sector must be blank for the first write */
  }
  g_app_pulse.persist_seq = s_seq;
  g_app_pulse.persist_addr = s_write_addr;
  g_app_pulse.persist_state = 1U;
}

static void persist_now(void)
{
  pulse_rec_t r;
  uint32_t addr = s_write_addr;

  if (!s_flash) return;
  if (addr == 0U) { app_pulse_load(); addr = s_write_addr; if (addr == 0U) return; }

  if (addr + PULSE_REC_SIZE > s_cur_base + PULSE_SLOT_SIZE) {                        /* slot full: continue in the other one, erased first */
    uint32_t other = (s_cur_base == PULSE_SLOT_A_ADDR) ? PULSE_SLOT_B_ADDR : PULSE_SLOT_A_ADDR;
    if (!w25q_erase_sector_4k(s_flash, other)) { g_app_pulse.persist_state = 0xE3U; return; }
    addr = other;
    s_cur_base = other;
  } else {
    pulse_rec_t probe;                                /* the slot is blank at this spot, or the unit would corrupt it */
    if (!w25q_read(s_flash, addr, (uint8_t *)&probe, sizeof(probe))) return;
    if (probe.seq != 0xFFFFFFFFUL || probe.count[0] != 0xFFFFFFFFUL) {
      if (!w25q_erase_sector_4k(s_flash, s_cur_base)) { g_app_pulse.persist_state = 0xE3U; return; }
      addr = s_cur_base;
    }
  }

  r.seq = s_seq + 1U;
  if (r.seq == 0U || r.seq == 0xFFFFFFFFUL) r.seq = 1U;
  for (uint8_t ch = 0U; ch < APP_PULSE_CHANNELS; ch++) r.count[ch] = g_app_pulse.count[ch];
  r.crc = app_id_crc32(&r, offsetof(pulse_rec_t, crc));
  if (!w25q_write(s_flash, addr, (const uint8_t *)&r, sizeof(r))) { g_app_pulse.persist_state = 0xE4U; return; }

  s_seq = r.seq;
  s_write_addr = addr + PULSE_REC_SIZE;
  for (uint8_t ch = 0U; ch < APP_PULSE_CHANNELS; ch++) s_saved[ch] = r.count[ch];
  s_dirty = 0U;
  g_app_pulse.persist_seq = s_seq;
  g_app_pulse.persist_addr = s_write_addr;
  g_app_pulse.persist_state = 2U;
  g_app_pulse.persist_saves++;
}

void app_pulse_set_total(uint8_t ch, uint32_t value)
{
  if (ch >= APP_PULSE_CHANNELS) return;
  app_pulse_set(ch, value);
  s_delta_base[ch] = value;     /* the next report's delta must not read the jump as pulses */
  s_dirty = 1U;
  s_last_save_ms = 0U;          /* save at the next pass */
}

void app_pulse_persist_service(uint32_t now_ms)
{
  uint8_t changed = s_dirty;
  for (uint8_t ch = 0U; ch < APP_PULSE_CHANNELS; ch++) {
    if (g_app_pulse.count[ch] != s_saved[ch]) changed = 1U;
  }
  if (!changed) return;
  if (s_last_save_ms != 0U && (uint32_t)(now_ms - s_last_save_ms) < PULSE_SAVE_EVERY_MS) return;
  s_last_save_ms = (now_ms == 0U) ? 1U : now_ms;
  persist_now();
}
