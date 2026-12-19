/* PC stand-ins for the hardware the points profile reaches: board inputs and relays, pulse counters, Modbus bus,
 * W25Q flash, clock and logs. Every value is deterministic, so the golden test output only changes when the
 * profile's behaviour changes. The test drives them through the host_* variables. */
#include "points_fakes.h"

#include "app_board_io.h"
#include "app_log.h"
#include "app_pulse.h"
#include "modbus_rtu_master.h"
#include "w25q16.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

GPIO_TypeDef host_gpio[9];
uint8_t host_bkpsram[4096];
EXTI_TypeDef host_exti;
char app_boot_id[48] = "host-boot-0001";

uint32_t host_tick;
uint8_t host_di[8];
uint32_t host_ai_mv[10];
uint32_t host_pulse_total[2];
uint32_t host_pulse_delta[2];
uint8_t host_relay[8];
uint8_t host_flash[W25Q_TOTAL_SIZE];
uint8_t host_internal_cfg[16384];
uint32_t host_modbus_calls;
FILE *host_out;

static void out(const char *fmt, ...)
{
  va_list ap;
  va_start(ap, fmt);
  vfprintf(host_out ? host_out : stdout, fmt, ap);
  va_end(ap);
}

void host_reset_flash(void) { memset(host_flash, 0xFF, sizeof(host_flash)); }

/* ---- HAL / RTOS ---- */
uint32_t HAL_GetTick(void) { return host_tick; }
void HAL_Delay(uint32_t ms) { host_tick += ms; }
GPIO_PinState HAL_GPIO_ReadPin(GPIO_TypeDef *port, uint16_t pin) { (void)port; (void)pin; return GPIO_PIN_RESET; }
void HAL_GPIO_WritePin(GPIO_TypeDef *port, uint16_t pin, GPIO_PinState state) { (void)port; (void)pin; (void)state; }
void HAL_PWR_EnableBkUpAccess(void) {}
HAL_StatusTypeDef HAL_PWREx_EnableBkUpReg(void) { return HAL_OK; }
void vTaskSuspendAll(void) {}
long xTaskResumeAll(void) { return 0; }
uint32_t osKernelGetTickCount(void) { return host_tick; }
osStatus_t osDelay(uint32_t ticks) { host_tick += ticks; return osOK; }

/* ---- console, logs, clock, identity, watchdog ---- */
void print(const char *fmt, ...) { (void)fmt; } /* console text is not part of the contract */
void app_log_critical(app_log_level_t level, const char *module, const char *event, const char *message,
                      int32_t value1, int32_t value2, const char *recovery)
{
  out("  LOG %d %s %s \"%s\" %ld %ld %s\n", (int)level, module ? module : "", event ? event : "",
      message ? message : "", (long)value1, (long)value2, recovery ? recovery : "");
}
void rtc_get_datetime_strings(char *ts_buf, int ts_buf_sz)
{
  uint32_t s = host_tick / 1000U;
  snprintf(ts_buf, (size_t)ts_buf_sz, "2026-12-19T10:%02lu:%02lu+05:30", (unsigned long)((s / 60U) % 60U),
           (unsigned long)(s % 60U));
}
void app_identity_note_config(const char *device_id) { out("  identity note_config %s\n", device_id ? device_id : "(null)"); }
void app_watchdog_force_refresh(void) {}
void debug_uart_set_enabled(uint8_t enabled) { out("  debug console %u\n", (unsigned)enabled); }

/* ---- board interface (app_board.h) ---- */
void *app_board_retained_ram(uint32_t size) { return size <= sizeof(host_bkpsram) ? host_bkpsram : NULL; }
void app_board_input_irq_mask(uint16_t gpio_pin) { host_exti.IMR &= ~(uint32_t)gpio_pin; }
void app_board_input_irq_rearm(uint16_t gpio_pin) { host_exti.PR = gpio_pin; host_exti.IMR |= gpio_pin; }

/* ---- board inputs and relays (B1-V4-C: 6 DI, 10 AI, 2 relays) ---- */
void app_di_read_all(uint8_t out8[8]) { memcpy(out8, host_di, 8); }
int8_t app_di_index_from_gpio_pin(uint16_t gpio_pin)
{
  for (int8_t i = 0; i < 8; i++) if (gpio_pin == (uint16_t)(1U << i)) return i;
  return -1;
}
uint16_t app_di_gpio_pin_from_index(uint8_t index) { return (index < 8U) ? (uint16_t)(1U << index) : 0U; }
void app_adc_read_all_mv(uint32_t out10_mv[10]) { memcpy(out10_mv, host_ai_mv, sizeof(host_ai_mv)); }
uint8_t app_adc_pop_sample_mv(uint32_t out10_mv[10]) { (void)out10_mv; return 0U; }
uint8_t app_adc_timed_sampler_is_running(void) { return 0U; }
uint8_t app_relay_count(void) { return 2U; }
static int relay_index(const char *key)
{
  if (!key || strncmp(key, "RO_", 3U) != 0) return -1;
  int n = atoi(key + 3);
  return (n >= 1 && n <= 2) ? n - 1 : -1;
}
uint8_t app_relay_command(const char *port_key, uint8_t on, const char **reason)
{
  int i = relay_index(port_key);
  if (i < 0) { if (reason) *reason = "unknown_port"; return 0U; }
  host_relay[i] = on ? 1U : 0U;
  out("  relay %s=%u\n", port_key, (unsigned)host_relay[i]);
  if (reason) *reason = NULL;
  return 1U;
}
uint8_t app_relay_state_by_key(const char *port_key)
{
  int i = relay_index(port_key);
  return (i < 0) ? 0U : host_relay[i];
}

/* ---- pulse counters P1 / P2 ---- */
void app_pulse_configure(uint8_t ch, uint32_t debounce_ms, uint32_t filter_ns, uint8_t edge)
{
  out("  pulse configure ch=%u debounce=%lu filter=%lu edge=%u\n", (unsigned)ch, (unsigned long)debounce_ms,
      (unsigned long)filter_ns, (unsigned)edge);
}
uint32_t app_pulse_count(uint8_t ch) { return (ch < 2U) ? host_pulse_total[ch] : 0U; }
uint32_t app_pulse_delta_take(uint8_t ch)
{
  if (ch >= 2U) return 0U;
  uint32_t d = host_pulse_delta[ch];
  host_pulse_delta[ch] = 0U;
  return d;
}
uint8_t app_pulse_input_active(uint8_t ch) { return (ch < 2U) ? 1U : 0U; }
void app_pulse_set_input_mode(uint32_t mode) { out("  input mode %lu\n", (unsigned long)mode); }

/* ---- Modbus bus: every register reads (slave * 257 + address * 31 + call number) ---- */
HAL_StatusTypeDef mbm_configure_serial(mbm_t *m, uint32_t baud, uint8_t data_bits, uint8_t stop_bits, uint8_t parity)
{
  (void)m;
  out("  modbus serial %lu %u%c%u\n", (unsigned long)baud, (unsigned)data_bits, parity == 0U ? 'N' : parity == 1U ? 'E' : 'O',
      (unsigned)stop_bits);
  return HAL_OK;
}
static HAL_StatusTypeDef fill(uint8_t slave_id, uint16_t start, uint16_t qty, uint16_t *regs, uint8_t bits)
{
  host_modbus_calls++;
  for (uint16_t i = 0; i < qty; i++) {
    uint16_t v = (uint16_t)(slave_id * 257U + (uint32_t)(start + i) * 31U + host_modbus_calls);
    regs[i] = bits ? (uint16_t)(v & 1U) : v;
  }
  return HAL_OK;
}
HAL_StatusTypeDef mbm_read_holding_03(mbm_t *m, uint8_t s, uint16_t a, uint16_t q, uint32_t t, uint16_t *o) { (void)m; (void)t; return fill(s, a, q, o, 0U); }
HAL_StatusTypeDef mbm_read_input_04(mbm_t *m, uint8_t s, uint16_t a, uint16_t q, uint32_t t, uint16_t *o) { (void)m; (void)t; return fill(s, a, q, o, 0U); }
HAL_StatusTypeDef mbm_read_coils_01(mbm_t *m, uint8_t s, uint16_t a, uint16_t q, uint32_t t, uint16_t *o) { (void)m; (void)t; return fill(s, a, q, o, 1U); }
HAL_StatusTypeDef mbm_read_discrete_inputs_02(mbm_t *m, uint8_t s, uint16_t a, uint16_t q, uint32_t t, uint16_t *o) { (void)m; (void)t; return fill(s, a, q, o, 1U); }
HAL_StatusTypeDef mbm_write_single_coil_05(mbm_t *m, uint8_t s, uint16_t a, uint8_t on, uint32_t t)
{ (void)m; (void)t; out("  modbus write fc5 slave=%u addr=%u on=%u\n", s, a, on); return HAL_OK; }
HAL_StatusTypeDef mbm_write_single_reg_06(mbm_t *m, uint8_t s, uint16_t a, uint16_t v, uint32_t t)
{ (void)m; (void)t; out("  modbus write fc6 slave=%u addr=%u value=%u\n", s, a, v); return HAL_OK; }
HAL_StatusTypeDef mbm_write_multi_regs_16(mbm_t *m, uint8_t s, uint16_t a, const uint16_t *r, uint8_t q, uint32_t t)
{
  (void)m; (void)t;
  out("  modbus write fc16 slave=%u addr=%u", s, a);
  for (uint8_t i = 0; i < q; i++) out(" %u", r[i]);
  out("\n");
  return HAL_OK;
}

/* ---- W25Q flash: NOR semantics (erase sets 0xFF, a write can only clear bits) ---- */
bool w25q_erase_sector_4k(W25Q_Handle *dev, uint32_t addr)
{
  (void)dev;
  addr &= ~(uint32_t)(W25Q_SECTOR_SIZE - 1U);
  if (addr + W25Q_SECTOR_SIZE > sizeof(host_flash)) return false;
  memset(&host_flash[addr], 0xFF, W25Q_SECTOR_SIZE);
  return true;
}
bool w25q_read(W25Q_Handle *dev, uint32_t addr, uint8_t *buf, uint32_t len)
{
  (void)dev;
  if (addr + len > sizeof(host_flash)) return false;
  memcpy(buf, &host_flash[addr], len);
  return true;
}
bool w25q_write(W25Q_Handle *dev, uint32_t addr, const uint8_t *buf, uint32_t len)
{
  (void)dev;
  if (addr + len > sizeof(host_flash)) return false;
  for (uint32_t i = 0; i < len; i++) host_flash[addr + i] &= buf[i];
  return true;
}
