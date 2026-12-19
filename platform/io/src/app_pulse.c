#include "app_pulse.h"
#include "app_board_io.h"
#include "app_identity_core.h"
#include <stddef.h>
#include <string.h>
#include "cmsis_os2.h"
#include "board_profile.h"


#define PULSE_DEFAULT_DEBOUNCE_US 5000UL
/* With a debounce time the pins are sampled by DMA at this rate, so a busy CPU
 * (or blocked interrupts) cannot lose or distort an edge. */
#define PULSE_SAMPLE_HZ           10000UL
#define PULSE_SAMPLE_US           (1000000UL / PULSE_SAMPLE_HZ)
#define PULSE_SAMPLES             2048U     /* 204.8 ms of history; the tick normally takes 10 at a time */

typedef struct {
  GPIO_TypeDef *port;
  uint16_t pin;
} pulse_pin_t;

static const pulse_pin_t s_pins[APP_PULSE_CHANNELS] = {
  {GPIOE, GPIO_PIN_5},   /* P1 */
  {APP_PULSE2_GPIO_PORT, APP_PULSE2_GPIO_PIN},   /* P2, wired onto the DI_2 pin (bench rework) */
};

/* The timer each channel is counted by when it is in hardware mode: the pin clocks the counter. */
typedef struct {
  TIM_TypeDef *tim;
  uint8_t timer_input;   /* 1 = channel 1 (TI1), 2 = channel 2 (TI2) */
  uint8_t pin_no;
  uint8_t af;
} pulse_timer_t;

static const pulse_timer_t s_timers[APP_PULSE_CHANNELS] = {
  {TIM9, 1U, 5U,  GPIO_AF3_TIM9},   /* P1: PE5  */
  {TIM1, 2U, 11U, GPIO_AF1_TIM1},   /* P2: PE11 */
};

app_pulse_state_t g_app_pulse;
static uint32_t s_delta_base[APP_PULSE_CHANNELS];
static uint32_t s_seq;                             /* newest flash record */

static volatile uint16_t s_samples[PULSE_SAMPLES];  /* GPIOE input register, written by DMA */
static uint32_t s_sample_read;
static uint32_t s_run[APP_PULSE_CHANNELS];          /* samples the newest level has held */

/*
 * Restart safety: totals and settings are copied to backup SRAM every
 * millisecond. It survives software, watchdog and update resets (and power loss
 * if VBAT is fed), so a restart does not fall back to the 10 s flash save.
 * Two slots written alternately: a reset in the middle of a write leaves the
 * other one valid. The alarm engine uses the start of the same SRAM.
 */
#define PULSE_BKP_ADDR   (BKPSRAM_BASE + 0x0F00UL)
#define PULSE_BKP_MAGIC  0x504C5331UL

typedef struct {
  uint32_t seq;
  uint32_t flash_seq;
  uint32_t count[APP_PULSE_CHANNELS];
  uint32_t delta_base[APP_PULSE_CHANNELS];
  uint32_t debounce_us[APP_PULSE_CHANNELS];
  uint32_t count_edge[APP_PULSE_CHANNELS];
  uint32_t input_mode;
  uint32_t check;
} pulse_bkp_t;

static pulse_bkp_t s_bkp_last;
static uint8_t s_bkp_live;                         /* totals are final: safe to copy */
static uint32_t s_restored_flash_seq;

static uint32_t bkp_check(const pulse_bkp_t *b)
{
  const uint32_t *w = (const uint32_t *)b;
  uint32_t h = PULSE_BKP_MAGIC;
  for (uint32_t i = 0U; i < offsetof(pulse_bkp_t, check) / 4U; i++) h = (h << 5) + h + w[i];
  return h;
}

static void bkp_restore(void)
{
  __HAL_RCC_PWR_CLK_ENABLE();
  HAL_PWR_EnableBkUpAccess();
  __HAL_RCC_BKPSRAM_CLK_ENABLE();
  (void)HAL_PWREx_EnableBkUpReg();

  const pulse_bkp_t *slot = (const pulse_bkp_t *)PULSE_BKP_ADDR;
  int best = -1;
  for (int i = 0; i < 2; i++) {
    if (slot[i].check != bkp_check(&slot[i])) continue;
    if (best < 0 || (int32_t)(slot[i].seq - slot[best].seq) > 0) best = i;
  }
  if (best < 0) return;

  s_bkp_last = slot[best];
  for (uint8_t ch = 0U; ch < APP_PULSE_CHANNELS; ch++) {
    g_app_pulse.count[ch] = s_bkp_last.count[ch];
    s_delta_base[ch] = s_bkp_last.delta_base[ch];
    g_app_pulse.debounce_us[ch] = s_bkp_last.debounce_us[ch];
    g_app_pulse.count_edge[ch] = s_bkp_last.count_edge[ch];
  }
  g_app_pulse.input_mode = s_bkp_last.input_mode;
  s_restored_flash_seq = s_bkp_last.flash_seq;
  g_app_pulse.restored = 1U;
  s_bkp_live = 1U;
}

static void bkp_store(void)
{
  if (!s_bkp_live) return;
  pulse_bkp_t b;
  b.seq = s_bkp_last.seq;
  b.flash_seq = s_seq;
  for (uint8_t ch = 0U; ch < APP_PULSE_CHANNELS; ch++) {
    b.count[ch] = g_app_pulse.count[ch];
    b.delta_base[ch] = s_delta_base[ch];
    b.debounce_us[ch] = g_app_pulse.debounce_us[ch];
    b.count_edge[ch] = g_app_pulse.count_edge[ch];
  }
  b.input_mode = g_app_pulse.input_mode;
  b.check = s_bkp_last.check;
  if (memcmp(&b, &s_bkp_last, sizeof(b)) == 0) return;
  b.seq++;
  b.check = bkp_check(&b);
  ((pulse_bkp_t *)PULSE_BKP_ADDR)[b.seq & 1U] = b;
  s_bkp_last = b;
}

/*
 * A channel configured with debounceMs 0 counts every wanted edge, with no
 * quiet-time filter:
 *   both channels count in hardware: a timer is clocked by the pin, so no edge
 *   costs CPU time. P1 = PE5 on TIM9 (verified on the bench to 1.5 MHz),
 *   P2 = PE11 on TIM1. The 1 ms tick adds each 16-bit timer to its 32-bit
 *   total, so the tick must not be held off for more than 65536 pulses (43 ms
 *   at 1.5 MHz).
 * With debounceMs > 0 both use the quiet-time filter: TIM8 makes DMA2 stream 2
 * copy the GPIOE input register into a ring buffer every 0.1 ms, and the 1 ms
 * tick runs the filter over the samples. A level counts once it has held for the
 * debounce time. No pin interrupt is used.
 */
#define PULSE_IRQ_PRIO        1U
/* Timer input filter: 2 samples at 168 MHz, about 12 ns. Do not raise it: at 1 MHz
 * and above one half of the signal after the 6N137 is only tens of ns wide, and
 * 8 samples counted nothing on the bench. */
#define PULSE_HW_FILTER       1U

static uint8_t  s_hw_on[APP_PULSE_CHANNELS];       /* the channel is being counted by its timer */
static uint16_t s_hw_last[APP_PULSE_CHANNELS];     /* timer count already added to the total */
static uint32_t s_applied[APP_PULSE_CHANNELS] = {0xFFFFFFFFUL, 0xFFFFFFFFUL};

static uint32_t cycles_per_us(void)
{
  return SystemCoreClock / 1000000UL;
}

/* MCU pin level that means "the input is active" for a pulse channel. */
static uint32_t active_level(void)
{
  return (g_app_pulse.input_mode == APP_INPUT_MODE_DRY) ? 0U : 1U;
}

static void pulse_apply_mode(void);
static void pulse_sampler_start(void);

void app_pulse_init(void)
{
  GPIO_InitTypeDef gi = {0};

  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->CYCCNT = 0U;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

  g_app_pulse.input_mode = APP_INPUT_MODE_WET;
  for (uint8_t i = 0U; i < APP_PULSE_CHANNELS; i++) {
    g_app_pulse.debounce_us[i] = PULSE_DEFAULT_DEBOUNCE_US;
    g_app_pulse.count_edge[i] = APP_PULSE_EDGE_ACTIVATE;
  }

  bkp_restore();            /* last totals and settings, so counting resumes at once */

  __HAL_RCC_GPIOE_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();
  gi.Mode = GPIO_MODE_INPUT;
  gi.Pull = GPIO_NOPULL;   /* external 4.7k pull-up to 3V3_ISO on the optocoupler output */
  for (uint8_t i = 0U; i < APP_PULSE_CHANNELS; i++) {
    gi.Pin = s_pins[i].pin;
    HAL_GPIO_Init(s_pins[i].port, &gi);
    g_app_pulse.pin_level[i] = (HAL_GPIO_ReadPin(s_pins[i].port, s_pins[i].pin) == GPIO_PIN_SET) ? 1U : 0U;
    g_app_pulse.stable_level[i] = g_app_pulse.pin_level[i];
  }
  __disable_irq();
  pulse_apply_mode();
  __enable_irq();
  pulse_sampler_start();
  g_app_pulse.magic = 0x50554C53UL;     /* from here the 1 ms tick services the counters */
}


/* Add what a timer counted since the last call to its channel. Called from the 1 ms tick only. */
static void pulse_hw_harvest(uint8_t ch)
{
  if (!s_hw_on[ch]) return;
  uint16_t now = (uint16_t)s_timers[ch].tim->CNT;
  uint16_t d = (uint16_t)(now - s_hw_last[ch]);
  s_hw_last[ch] = now;
  g_app_pulse.count[ch] += d;
  g_app_pulse.raw_edges[ch] += d;
}

/* Timer input filter (TIM1 and TIM9 share the APB2 timer clock): the line must hold N samples in a row before an edge is accepted, so anything shorter than
 * that is ignored. Pick the shortest setting that rejects at least `ns` (the longest the timer has if none does).
 * ns = 0 gives the default, the shortest setting (PULSE_HW_FILTER). */
static void pulse_filter_pick(uint32_t ns, uint32_t *ckd_out, uint32_t *ic1f_out, uint32_t *actual_ns)
{
  static const uint8_t samples[16] = {0, 2, 4, 8, 6, 8, 6, 8, 6, 8, 5, 6, 8, 5, 6, 8};
  static const uint8_t divider[16] = {0, 1, 1, 1, 2, 2, 4, 4, 8, 8, 16, 16, 16, 32, 32, 32};
  uint32_t pclk2 = HAL_RCC_GetPCLK2Freq();
  uint32_t fck = ((RCC->CFGR & RCC_CFGR_PPRE2) == 0U) ? pclk2 : (pclk2 * 2U);   /* TIM1 / TIM9 clock */
  uint32_t best_ckd = 0U, best_ic = PULSE_HW_FILTER;
  uint64_t best_t = 0U;
  uint8_t have = 0U;

  for (uint32_t ckd = 0U; ckd <= 2U; ckd++) {
    for (uint32_t ic = 1U; ic <= 15U; ic++) {
      if (ic <= 3U && ckd != 0U) continue;                 /* settings 1 to 3 sample at the timer clock */
      uint64_t cycles = (ic <= 3U) ? samples[ic] : ((uint64_t)samples[ic] * divider[ic] << ckd);
      uint64_t t = cycles * 1000000000ULL / fck;
      uint8_t better;
      if (ns == 0U) better = (!have || t < best_t);
      else if (t >= ns) better = (!have || best_t < ns || t < best_t);
      else better = (!have || (best_t < ns && t > best_t));
      if (better) { have = 1U; best_t = t; best_ckd = ckd; best_ic = ic; }
    }
  }
  *ckd_out = best_ckd;
  *ic1f_out = best_ic;
  *actual_ns = (uint32_t)best_t;
}

/* Hand the channel's pin to its timer, clocked by the wanted edge. */
static void pulse_hw_start(uint8_t ch, uint32_t edge, uint32_t level_after)
{
  const pulse_timer_t *t = &s_timers[ch];
  TIM_TypeDef *tim = t->tim;
  uint32_t ckd, icf, actual;
  pulse_filter_pick(g_app_pulse.filter_ns[ch], &ckd, &icf, &actual);
  g_app_pulse.filter_actual_ns[ch] = actual;

  if (tim == TIM9) __HAL_RCC_TIM9_CLK_ENABLE();
  else             __HAL_RCC_TIM1_CLK_ENABLE();
  tim->CR1 = 0U;
  tim->SMCR = 0U;
  tim->PSC = 0U;
  tim->ARR = 0xFFFFU;
  tim->CCER = 0U;

  uint32_t ccer = 0U;
  uint32_t ts;                                   /* which signal clocks the counter */
  uint32_t falling = (edge != APP_PULSE_EDGE_BOTH && !level_after) ? 1U : 0U;
  if (t->timer_input == 1U) {
    tim->CCMR1 = TIM_CCMR1_CC1S_0 | (icf << TIM_CCMR1_IC1F_Pos);
    if (falling) ccer = TIM_CCER_CC1P;
    /* TI1FP1 (one edge) or the TI1 edge detector (both edges). */
    ts = (edge == APP_PULSE_EDGE_BOTH) ? TIM_SMCR_TS_2 : (TIM_SMCR_TS_2 | TIM_SMCR_TS_0);
  } else {
    tim->CCMR1 = TIM_CCMR1_CC2S_0 | (icf << TIM_CCMR1_IC2F_Pos);
    if (falling) ccer = TIM_CCER_CC2P;
    if (edge == APP_PULSE_EDGE_BOTH) ccer = TIM_CCER_CC2P | TIM_CCER_CC2NP;   /* TI2FP2 on both edges */
    ts = TIM_SMCR_TS_2 | TIM_SMCR_TS_1;          /* TI2FP2 */
  }
  tim->CCER = ccer;
  tim->SMCR = ts | TIM_SMCR_SMS_2 | TIM_SMCR_SMS_1 | TIM_SMCR_SMS_0;   /* external clock mode 1 */

  uint32_t shift = (t->pin_no & 7U) * 4U;
  GPIOE->AFR[t->pin_no >> 3U] = (GPIOE->AFR[t->pin_no >> 3U] & ~(0xFUL << shift)) | ((uint32_t)t->af << shift);
  GPIOE->MODER = (GPIOE->MODER & ~(3UL << (t->pin_no * 2U))) | (2UL << (t->pin_no * 2U));
  tim->EGR = TIM_EGR_UG;
  tim->CNT = 0U;
  s_hw_last[ch] = 0U;
  tim->CR1 = TIM_CR1_CEN | (ckd << TIM_CR1_CKD_Pos);
  s_hw_on[ch] = 1U;
}

static void pulse_hw_stop(uint8_t ch)
{
  if (!s_hw_on[ch]) return;
  pulse_hw_harvest(ch);
  s_hw_on[ch] = 0U;
  s_timers[ch].tim->CR1 = 0U;
  s_timers[ch].tim->SMCR = 0U;
  GPIOE->MODER &= ~(3UL << (s_timers[ch].pin_no * 2U));
  g_app_pulse.stable_level[ch] = (HAL_GPIO_ReadPin(s_pins[ch].port, s_pins[ch].pin) == GPIO_PIN_SET) ? 1U : 0U;
}

/* Set each channel up for the mode it is configured for. Called from the 1 ms
 * tick, so a changed setting applies within a millisecond. */
static void pulse_apply_mode(void)
{
  for (uint8_t ch = 0U; ch < APP_PULSE_CHANNELS; ch++) {
    uint32_t fast = (g_app_pulse.debounce_us[ch] == 0U) ? 1U : 0U;
    uint32_t edge = g_app_pulse.count_edge[ch];
    uint32_t key = fast | (edge << 1) | (active_level() << 3) | ((g_app_pulse.filter_ns[ch] & 0x7FFFU) << 4);
    if (key == s_applied[ch]) continue;
    s_applied[ch] = key;

    uint32_t pin = s_pins[ch].pin;
    uint32_t level_after = (edge == APP_PULSE_EDGE_RELEASE) ? (active_level() ^ 1U) : active_level();

    __disable_irq();
    pulse_hw_stop(ch);
    EXTI->IMR &= ~pin;             /* counted by the timer or from the samples, never by interrupt */
    EXTI->PR = pin;
    g_app_pulse.pending[ch] = 0U;
    s_run[ch] = 0U;
    g_app_pulse.pin_level[ch] = (HAL_GPIO_ReadPin(s_pins[ch].port, s_pins[ch].pin) == GPIO_PIN_SET) ? 1U : 0U;
    g_app_pulse.stable_level[ch] = g_app_pulse.pin_level[ch];
    if (fast) pulse_hw_start(ch, edge, level_after);
    __enable_irq();
  }
}

/* A level has held for the debounce time: count it if it is the wanted change. */
static void pulse_settle(uint8_t ch, uint32_t level, uint32_t t)
{
  if (level == g_app_pulse.stable_level[ch]) return;      /* bounce that returned to the same level */
  g_app_pulse.stable_level[ch] = level;

  uint8_t activating = (level == active_level()) ? 1U : 0U;
  uint8_t wanted;
  switch (g_app_pulse.count_edge[ch]) {
    case APP_PULSE_EDGE_RELEASE: wanted = activating ? 0U : 1U; break;
    case APP_PULSE_EDGE_BOTH:    wanted = 1U; break;
    default:                     wanted = activating; break;
  }
  if (wanted) {
    g_app_pulse.last_accept_us[ch] = t / cycles_per_us();
    g_app_pulse.count[ch]++;
  } else {
    g_app_pulse.rejected[ch]++;
  }
}

/* The pulse pins raise no interrupt; this only keeps a stray one from being taken for a digital input. */
uint8_t app_pulse_edge_isr(uint16_t gpio_pin)
{
  for (uint8_t ch = 0U; ch < APP_PULSE_CHANNELS; ch++) {
    if (s_pins[ch].pin == gpio_pin) return 1U;
  }
  return 0U;
}

static void pulse_sampler_start(void)
{
  __HAL_RCC_DMA2_CLK_ENABLE();
  __HAL_RCC_TIM8_CLK_ENABLE();

  DMA2_Stream2->CR = 0U;
  while (DMA2_Stream2->CR & DMA_SxCR_EN) {}
  DMA2->LIFCR = DMA_LIFCR_CTCIF2 | DMA_LIFCR_CHTIF2 | DMA_LIFCR_CTEIF2 | DMA_LIFCR_CDMEIF2 | DMA_LIFCR_CFEIF2;
  DMA2_Stream2->PAR = (uint32_t)&GPIOE->IDR;
  DMA2_Stream2->M0AR = (uint32_t)s_samples;
  DMA2_Stream2->NDTR = PULSE_SAMPLES;
  DMA2_Stream2->FCR = 0U;
  DMA2_Stream2->CR = (7UL << DMA_SxCR_CHSEL_Pos) | DMA_SxCR_PSIZE_0 | DMA_SxCR_MSIZE_0 |
                     DMA_SxCR_MINC | DMA_SxCR_CIRC;     /* channel 7 = TIM8_CH1 */
  DMA2_Stream2->CR |= DMA_SxCR_EN;

  uint32_t pclk2 = HAL_RCC_GetPCLK2Freq();
  uint32_t fck = ((RCC->CFGR & RCC_CFGR_PPRE2) == 0U) ? pclk2 : (pclk2 * 2U);
  TIM8->CR1 = 0U;
  TIM8->PSC = 0U;
  TIM8->ARR = fck / PULSE_SAMPLE_HZ - 1U;
  TIM8->CCR1 = 0U;
  TIM8->EGR = TIM_EGR_UG;
  TIM8->SR = 0U;
  TIM8->DIER = TIM_DIER_CC1DE;
  s_sample_read = 0U;
  TIM8->CR1 = TIM_CR1_CEN;
}

/* Quiet-time filter over the samples taken since the last call: a change counts
 * once the line has held the new level for debounce_us. */
static void pulse_sample_process(void)
{
  uint32_t write = (PULSE_SAMPLES - DMA2_Stream2->NDTR) % PULSE_SAMPLES;
  uint32_t t = DWT->CYCCNT;

  while (s_sample_read != write) {
    uint32_t idr = s_samples[s_sample_read];
    s_sample_read = (s_sample_read + 1U) % PULSE_SAMPLES;

    for (uint8_t ch = 0U; ch < APP_PULSE_CHANNELS; ch++) {
      if (s_hw_on[ch]) continue;
      uint32_t level = (idr & s_pins[ch].pin) ? 1U : 0U;
      if (level != g_app_pulse.pin_level[ch]) {
        g_app_pulse.pin_level[ch] = level;
        g_app_pulse.raw_edges[ch]++;
        g_app_pulse.pending[ch] = 1U;
        s_run[ch] = 0U;
      } else if (g_app_pulse.pending[ch] &&
                 ++s_run[ch] >= g_app_pulse.debounce_us[ch] / PULSE_SAMPLE_US) {
        g_app_pulse.pending[ch] = 0U;
        pulse_settle(ch, level, t);
      }
    }
  }
}

void app_pulse_tick_1ms(void)
{
  if (g_app_pulse.magic != 0x50554C53UL) return;   /* SysTick runs before app_pulse_init() */
  pulse_apply_mode();
  for (uint8_t ch = 0U; ch < APP_PULSE_CHANNELS; ch++) {
    pulse_hw_harvest(ch);
    if (s_hw_on[ch]) {     /* keep the reported input state current */
      uint32_t now = (HAL_GPIO_ReadPin(s_pins[ch].port, s_pins[ch].pin) == GPIO_PIN_SET) ? 1U : 0U;
      g_app_pulse.pin_level[ch] = now;
      g_app_pulse.stable_level[ch] = now;
    }
  }
  pulse_sample_process();
  bkp_store();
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
void app_pulse_configure(uint8_t ch, uint32_t debounce_ms, uint32_t filter_ns, uint8_t edge)
{
  if (ch >= APP_PULSE_CHANNELS) return;
  if (debounce_ms > 10000UL) debounce_ms = 10000UL;
  if (filter_ns != 0U) {                      /* hardware filter: the timer counts, no debounce time */
    g_app_pulse.filter_ns[ch] = filter_ns;
    g_app_pulse.debounce_us[ch] = 0U;
  } else {
    g_app_pulse.filter_ns[ch] = 0U;
    g_app_pulse.debounce_us[ch] = debounce_ms * 1000UL;
  }
  g_app_pulse.count_edge[ch] = (edge <= APP_PULSE_EDGE_BOTH) ? edge : APP_PULSE_EDGE_ACTIVATE;
}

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
    __disable_irq();
    s_seq = best_seq;
    /* A backup older than the flash (left by an earlier firmware) is not used. */
    if (g_app_pulse.restored && best_seq > s_restored_flash_seq + 1U) {
      g_app_pulse.restored = 0U;
      for (uint8_t ch = 0U; ch < APP_PULSE_CHANNELS; ch++) g_app_pulse.count[ch] = 0U;
    }
    for (uint8_t ch = 0U; ch < APP_PULSE_CHANNELS; ch++) {
      s_saved[ch] = best.count[ch];
      if (!g_app_pulse.restored) {        /* add what has been counted since this boot */
        g_app_pulse.count[ch] += best.count[ch];
        s_delta_base[ch] = best.count[ch];
      }
    }
    __enable_irq();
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
  s_bkp_live = 1U;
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
