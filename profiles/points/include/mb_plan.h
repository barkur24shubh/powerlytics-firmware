#ifndef MB_PLAN_H
#define MB_PLAN_H

/* Groups a slave's register reads into as few Modbus requests as possible (host-tested, no hardware). */

#include <stdint.h>
#include "modbus_config.h"

/* Registers that may be read in between two reads to join them; reading a few unused registers costs less than a request. */
#define MB_PLAN_MAX_GAP 16U
/* Modbus allows at most 125 registers in one FC3/FC4 response. */
#define MB_PLAN_MAX_QTY 125U

typedef struct {
  uint8_t  func;
  uint8_t  first;   /* index into the order array */
  uint8_t  count;   /* reads in this group */
  uint8_t  reserved;
  uint16_t start;
  uint16_t qty;
} mb_group_t;

/*
 * Plans the requests for `n` reads. FC3 and FC4 reads with the same function code are joined when the next one starts at
 * most MB_PLAN_MAX_GAP registers after the group's end and the group stays within MB_PLAN_MAX_QTY registers. Coil and
 * discrete-input reads, and reads with solo[i] != 0 (a meter refused them in a group), get a request of their own.
 * order[] receives the read indices group by group; groups[] receives at most `n` groups. Returns the group count.
 */
uint8_t mb_plan_groups(const mb_read_item_t *reads, uint8_t n, const uint8_t *solo, mb_group_t *groups, uint8_t *order);

#endif
