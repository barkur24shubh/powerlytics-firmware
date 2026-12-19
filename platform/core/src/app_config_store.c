#include "app_config_store.h"

#include "w25q16.h"
#include "debug_uart.h"

#include <stddef.h>
#include <string.h>

typedef struct {
  uint32_t magic;
  uint32_t seq;
  uint32_t length;
  uint32_t crc32;      /* over the body bytes */
  uint32_t hdr_crc32;  /* over the four fields above */
} cfg_slot_hdr_t;

uint32_t app_crc32_update(uint32_t crc, const void *data, uint32_t len)
{
  const uint8_t *p = (const uint8_t*)data;

  for (uint32_t i = 0; i < len; i++) {
    crc ^= p[i];
    for (int b = 0; b < 8; b++) {
      uint32_t mask = -(crc & 1u);
      crc = (crc >> 1) ^ (0xEDB88320u & mask);
    }
  }
  return crc;
}

static uint32_t slot_hdr_crc(const cfg_slot_hdr_t *h)
{
  return ~app_crc32_update(0xFFFFFFFFu, h, (uint32_t)offsetof(cfg_slot_hdr_t, hdr_crc32));
}

/* Reads a slot header; returns 1 when it describes a plausible body. */
static uint8_t slot_read_hdr(const app_config_store_t *s, W25Q_Handle *flash, uint32_t addr, cfg_slot_hdr_t *h)
{
  if (!flash || !w25q_read(flash, addr, (uint8_t *)h, sizeof(*h))) return 0U;
  if (h->magic != s->magic || h->length > s->body_size || !s->length_ok(h->length)) return 0U;
  return (slot_hdr_crc(h) == h->hdr_crc32) ? 1U : 0U;
}

static uint8_t slot_read_body(const app_config_store_t *s, W25Q_Handle *flash, uint32_t addr,
                              const cfg_slot_hdr_t *h, void *out)
{
  memset(out, 0, s->body_size);
  if (!w25q_read(flash, addr + APP_CONFIG_STORE_HDR_SIZE, (uint8_t *)out, h->length)) return 0U;
  if (~app_crc32_update(0xFFFFFFFFu, out, h->length) != h->crc32) return 0U;
  return s->body_ok(out, h->length);
}

/* Newest valid slot: sets *addr / *seq and returns 1, or 0 when none. */
static uint8_t slot_newest(const app_config_store_t *s, W25Q_Handle *flash, uint32_t *addr, uint32_t *seq)
{
  cfg_slot_hdr_t a, b;
  uint8_t va = slot_read_hdr(s, flash, s->slot_a, &a);
  uint8_t vb = slot_read_hdr(s, flash, s->slot_b, &b);
  if (!va && !vb) return 0U;
  if (va && (!vb || (int32_t)(a.seq - b.seq) > 0)) { *addr = s->slot_a; *seq = a.seq; }
  else { *addr = s->slot_b; *seq = b.seq; }
  return 1U;
}

uint8_t app_config_store_load(const app_config_store_t *s, void *flash_handle, void *out)
{
  W25Q_Handle *flash = (W25Q_Handle *)flash_handle;
  cfg_slot_hdr_t h[2];
  uint8_t v[2] = { slot_read_hdr(s, flash, s->slot_a, &h[0]), slot_read_hdr(s, flash, s->slot_b, &h[1]) };
  const uint32_t addr[2] = { s->slot_a, s->slot_b };
  /* newest first, then the other one */
  int first = (v[0] && (!v[1] || (int32_t)(h[0].seq - h[1].seq) > 0)) ? 0 : 1;
  for (int k = 0; k < 2; k++) {
    int i = (k == 0) ? first : 1 - first;
    if (v[i] && slot_read_body(s, flash, addr[i], &h[i], out)) {
      if (k == 1) print("%s newest copy unreadable, using the older one seq=%lu\r\n", s->log_tag, (unsigned long)h[i].seq);
      return 1U;
    }
  }
  return 0U;
}

uint8_t app_config_store_save(const app_config_store_t *s, void *flash_handle, const void *body, uint32_t length)
{
  W25Q_Handle *flash = (W25Q_Handle *)flash_handle;
  if (!flash || !body || length > s->body_size || APP_CONFIG_STORE_HDR_SIZE + length > s->span) return 0U;

  /* Write over the older (or invalid) copy; keep the newest one intact. */
  uint32_t newest_addr = 0U, newest_seq = 0U;
  uint8_t have = slot_newest(s, flash, &newest_addr, &newest_seq);
  uint32_t target = (have && newest_addr == s->slot_a) ? s->slot_b : s->slot_a;
  cfg_slot_hdr_t h = {
    .magic = s->magic,
    .seq = have ? newest_seq + 1U : 1U,
    .length = length,
    .crc32 = ~app_crc32_update(0xFFFFFFFFu, body, length),
  };
  h.hdr_crc32 = slot_hdr_crc(&h);

  for (uint32_t off = 0U; off < s->span; off += W25Q_SECTOR_SIZE) {
    if (!w25q_erase_sector_4k(flash, target + off)) return 0U;
  }
  if (!w25q_write(flash, target + APP_CONFIG_STORE_HDR_SIZE, (const uint8_t *)body, length)) return 0U;

  /* Verify the body before committing the header. */
  static uint8_t chk[256];
  for (uint32_t off = 0U; off < length; off += sizeof(chk)) {
    uint32_t n = length - off;
    if (n > sizeof(chk)) n = sizeof(chk);
    if (!w25q_read(flash, target + APP_CONFIG_STORE_HDR_SIZE + off, chk, n)) return 0U;
    if (memcmp(chk, (const uint8_t *)body + off, n) != 0) return 0U;
  }
  if (!w25q_write(flash, target, (const uint8_t *)&h, sizeof(h))) return 0U;

  cfg_slot_hdr_t back;
  if (!slot_read_hdr(s, flash, target, &back) || back.seq != h.seq) return 0U;
  print("%s saved to slot %c seq=%lu\r\n", s->log_tag,
        (target == s->slot_a) ? 'A' : 'B', (unsigned long)h.seq);
  return 1U;
}
