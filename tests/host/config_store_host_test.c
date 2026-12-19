/* The shared A/B config store (platform/core/src/app_config_store.c) on a fake NOR flash:
 * alternating slots, sequence numbers, a power cut at every step of a save, and a corrupt newest copy. */
#include "app_config_store.h"
#include "w25q16.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define FLASH_SIZE 0x10000U
static uint8_t flash_mem[FLASH_SIZE];
static int ops_left = -1; /* flash operations allowed before the "power cut"; -1 = unlimited */
static W25Q_Handle dev;

static int op(void) { if (ops_left == 0) return 0; if (ops_left > 0) ops_left--; return 1; }
bool w25q_read(W25Q_Handle *d, uint32_t a, uint8_t *b, uint32_t n) { (void)d; memcpy(b, flash_mem + a, n); return true; }
bool w25q_write(W25Q_Handle *d, uint32_t a, const uint8_t *b, uint32_t n) {
  (void)d; if (!op()) return false;
  for (uint32_t i = 0; i < n; i++) flash_mem[a + i] &= b[i]; /* NOR: program only clears bits */
  return true;
}
bool w25q_erase_sector_4k(W25Q_Handle *d, uint32_t a) { (void)d; if (!op()) return false; memset(flash_mem + (a & ~0xFFFU), 0xFF, 4096); return true; }
void print(const char *fmt, ...) { (void)fmt; }

typedef struct { uint32_t version; uint32_t value; char text[300]; } body_t;
static uint8_t length_ok(uint32_t n) { return n == sizeof(body_t) ? 1U : 0U; }
static uint8_t body_ok(void *b, uint32_t n) { (void)n; return ((body_t *)b)->version == 7U ? 1U : 0U; }
static const app_config_store_t store = {
  .magic = 0x54534554UL, .slot_a = 0x1000, .slot_b = 0x3000, .span = 0x2000, .body_size = sizeof(body_t),
  .length_ok = length_ok, .body_ok = body_ok, .log_tag = "[TEST]",
};

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)

static body_t make(uint32_t v) { body_t b; memset(&b, 0, sizeof(b)); b.version = 7U; b.value = v; snprintf(b.text, sizeof(b.text), "value %u", (unsigned)v); return b; }
static uint32_t loaded(void) { body_t b; return app_config_store_load(&store, &dev, &b) ? b.value : 0U; }

int main(void)
{
  memset(flash_mem, 0xFF, sizeof(flash_mem));
  body_t b;
  CHECK(!app_config_store_load(&store, &dev, &b));               /* blank flash */
  CHECK(!app_config_store_load(&store, NULL, &b));               /* no flash */

  body_t v1 = make(1), v2 = make(2), v3 = make(3);
  CHECK(app_config_store_save(&store, &dev, &v1, sizeof(v1)));
  CHECK(loaded() == 1U);
  CHECK(app_config_store_save(&store, &dev, &v2, sizeof(v2)));   /* goes to the other slot */
  CHECK(loaded() == 2U);
  CHECK(memcmp(flash_mem + 0x1000 + APP_CONFIG_STORE_HDR_SIZE, &v1, sizeof(v1)) == 0); /* A still holds v1 */

  /* A power cut after every possible number of flash operations: the load is always v2 or v3, never nothing. */
  uint8_t saved[FLASH_SIZE];
  memcpy(saved, flash_mem, sizeof(saved));
  int completed = 0;
  for (int cut = 0; cut < 12; cut++) {
    memcpy(flash_mem, saved, sizeof(saved));
    ops_left = cut;
    uint8_t ok = app_config_store_save(&store, &dev, &v3, sizeof(v3));
    ops_left = -1;
    uint32_t got = loaded();
    CHECK(got == 2U || got == 3U);
    if (ok) { CHECK(got == 3U); completed++; }
  }
  CHECK(completed > 0);

  /* A corrupt newest body falls back to the older copy. */
  memcpy(flash_mem, saved, sizeof(saved));
  CHECK(app_config_store_save(&store, &dev, &v3, sizeof(v3)));   /* v3 over v1 in A; B has v2 */
  flash_mem[0x1000 + APP_CONFIG_STORE_HDR_SIZE + 10] ^= 0x01U;
  CHECK(loaded() == 2U);

  /* The profile's own check is applied, and an unknown length is refused. */
  memcpy(flash_mem, saved, sizeof(saved));
  body_t bad = make(4); bad.version = 6U;
  CHECK(app_config_store_save(&store, &dev, &bad, sizeof(bad))); /* written to A, but the profile refuses it */
  CHECK(loaded() == 2U);
  CHECK(!app_config_store_save(&store, &dev, &v3, 0x2000));      /* does not fit a slot */

  if (failures == 0) puts("config store ok");
  return failures ? 1 : 0;
}
