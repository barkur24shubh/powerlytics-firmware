/* Host test for mb_plan_groups: which register reads share one Modbus request. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "mb_plan.h"

/* Sized for the largest variant (2 x 20), independent of this build's MODBUS_MAX_READS_PER_SLAVE. */
#define TEST_MAX_READS 32
static mb_read_item_t R[TEST_MAX_READS];
static mb_group_t G[TEST_MAX_READS];
static uint8_t O[TEST_MAX_READS];
static uint8_t S[TEST_MAX_READS];
static int failures;

#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static void read_at(uint8_t i, uint8_t func, uint16_t start, uint8_t qty) { R[i].func = func; R[i].start_reg = start; R[i].qty = qty; }
static void reset(void) { memset(R, 0, sizeof(R)); memset(G, 0, sizeof(G)); memset(O, 0, sizeof(O)); memset(S, 0, sizeof(S)); }

/* Every read appears exactly once in order[], and each lies inside its group's register range. */
static void check_cover(uint8_t n, uint8_t gc)
{
  uint8_t seen[TEST_MAX_READS] = {0};
  unsigned total = 0;
  for (uint8_t g = 0; g < gc; g++) {
    for (uint8_t k = 0; k < G[g].count; k++) {
      uint8_t ri = O[G[g].first + k];
      CHECK(ri < n);
      seen[ri]++;
      total++;
      CHECK(R[ri].func == G[g].func);
      CHECK(R[ri].start_reg >= G[g].start);
      CHECK(R[ri].start_reg + (R[ri].qty ? R[ri].qty : 1) <= G[g].start + G[g].qty);
    }
    CHECK(G[g].qty <= MB_PLAN_MAX_QTY);
  }
  CHECK(total == n);
  for (uint8_t i = 0; i < n; i++) CHECK(seen[i] == 1);
}

int main(void)
{
  /* The bench MFM384: 20 float32 FC4 reads at 0..62 in configuration order (not sorted): one request, 64 registers. */
  reset();
  const uint16_t mfm[20] = {42, 58, 54, 56, 0, 2, 4, 8, 10, 12, 16, 18, 20, 24, 26, 28, 44, 46, 60, 62};
  for (uint8_t i = 0; i < 20; i++) read_at(i, 4, mfm[i], 2);
  uint8_t gc = mb_plan_groups(R, 20, S, G, O);
  CHECK(gc == 1);
  CHECK(G[0].start == 0 && G[0].qty == 64 && G[0].count == 20 && G[0].func == 4);
  check_cover(20, gc);

  /* A gap over MB_PLAN_MAX_GAP splits; a gap of exactly MB_PLAN_MAX_GAP joins. */
  reset();
  read_at(0, 4, 0, 2);
  read_at(1, 4, 2 + MB_PLAN_MAX_GAP, 2);
  read_at(2, 4, 200, 2);
  gc = mb_plan_groups(R, 3, S, G, O);
  CHECK(gc == 2);
  CHECK(G[0].start == 0 && G[0].count == 2 && G[1].start == 200);
  check_cover(3, gc);

  /* Different function codes never share a request. */
  reset();
  read_at(0, 3, 10, 2);
  read_at(1, 4, 10, 2);
  read_at(2, 3, 12, 1);
  gc = mb_plan_groups(R, 3, S, G, O);
  CHECK(gc == 2);
  check_cover(3, gc);

  /* A request never exceeds 125 registers, even when every gap is small. */
  reset();
  for (uint8_t i = 0; i < 20; i++) read_at(i, 3, (uint16_t)(i * 10), 2);
  gc = mb_plan_groups(R, 20, S, G, O);
  CHECK(gc == 2);
  CHECK(G[0].start == 0 && G[0].qty == 122 && G[0].count == 13 && G[1].start == 130);
  check_cover(20, gc);

  /* A read a meter refused in a group (solo) gets a request of its own; the others still group. */
  reset();
  for (uint8_t i = 0; i < 4; i++) read_at(i, 4, (uint16_t)(i * 2), 2);
  S[2] = 1;
  gc = mb_plan_groups(R, 4, S, G, O);
  CHECK(gc == 2);
  CHECK(G[0].count == 3 && G[1].count == 1 && O[G[1].first] == 2);
  check_cover(4, gc);

  /* Coils and discrete inputs (bit reads) are never grouped. */
  reset();
  read_at(0, 1, 0, 1);
  read_at(1, 1, 1, 1);
  read_at(2, 2, 5, 1);
  gc = mb_plan_groups(R, 3, S, G, O);
  CHECK(gc == 3);
  check_cover(3, gc);

  /* Two reads of the same register (e.g. a value and a bit of it) share one request; qty 0 counts as 1. */
  reset();
  read_at(0, 3, 300, 1);
  read_at(1, 3, 300, 0);
  gc = mb_plan_groups(R, 2, S, G, O);
  CHECK(gc == 1 && G[0].qty == 1 && G[0].count == 2);
  check_cover(2, gc);

  /* No reads: no groups. */
  reset();
  CHECK(mb_plan_groups(R, 0, S, G, O) == 0);

  if (failures) return 1;
  printf("mb_plan: all checks passed\n");
  return 0;
}
