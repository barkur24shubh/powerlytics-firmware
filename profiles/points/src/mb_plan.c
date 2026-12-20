#include "mb_plan.h"

static uint16_t qty_of(const mb_read_item_t *r) { return r->qty ? r->qty : 1U; }
static uint8_t groupable(const mb_read_item_t *r, const uint8_t *solo, uint8_t i)
{
  return (uint8_t)((r->func == 3U || r->func == 4U) && !(solo && solo[i]));
}

uint8_t mb_plan_groups(const mb_read_item_t *reads, uint8_t n, const uint8_t *solo, mb_group_t *groups, uint8_t *order)
{
  if (!reads || !groups || !order) return 0U;

  /* Sort indices by (groupable first, function code, start address); insertion sort, n is at most a few dozen. */
  for (uint8_t i = 0U; i < n; i++) order[i] = i;
  for (uint8_t i = 1U; i < n; i++) {
    uint8_t v = order[i];
    const mb_read_item_t *a = &reads[v];
    uint32_t ka = ((uint32_t)!groupable(a, solo, v) << 24) | ((uint32_t)a->func << 16) | a->start_reg;
    int j = (int)i - 1;
    while (j >= 0) {
      const mb_read_item_t *b = &reads[order[j]];
      uint32_t kb = ((uint32_t)!groupable(b, solo, order[j]) << 24) | ((uint32_t)b->func << 16) | b->start_reg;
      if (kb <= ka) break;
      order[j + 1] = order[j];
      j--;
    }
    order[j + 1] = v;
  }

  uint8_t gc = 0U;
  for (uint8_t k = 0U; k < n; k++) {
    const mb_read_item_t *r = &reads[order[k]];
    uint32_t r_end = (uint32_t)r->start_reg + qty_of(r);
    if (gc > 0U && groupable(r, solo, order[k])) {
      mb_group_t *g = &groups[gc - 1U];
      const mb_read_item_t *head = &reads[order[g->first]];
      uint32_t g_end = (uint32_t)g->start + g->qty;
      uint32_t new_end = r_end > g_end ? r_end : g_end;
      if (groupable(head, solo, order[g->first]) && head->func == r->func &&
          r->start_reg <= g_end + MB_PLAN_MAX_GAP && new_end - g->start <= MB_PLAN_MAX_QTY) {
        g->qty = (uint16_t)(new_end - g->start);
        g->count++;
        continue;
      }
    }
    groups[gc].func = r->func;
    groups[gc].first = k;
    groups[gc].count = 1U;
    groups[gc].reserved = 0U;
    groups[gc].start = r->start_reg;
    groups[gc].qty = qty_of(r);
    gc++;
  }
  return gc;
}
