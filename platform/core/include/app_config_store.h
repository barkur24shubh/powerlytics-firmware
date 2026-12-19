#ifndef APP_CONFIG_STORE_H
#define APP_CONFIG_STORE_H

/*
 * A power-safe store for one configuration body in the external W25Q flash, shared by every profile.
 *
 * Two copies (A/B), each `span` bytes. A slot is one 256-byte header page, then the body:
 *   header = magic, seq, length, crc32 (of the body), hdr_crc32 (of the four fields before it)
 * A save goes to the copy that is NOT the newest valid one: erase it, write the body, read the body back,
 * and only then write the header. Power lost at any point leaves the previous copy valid. A load takes the
 * valid copy with the highest sequence, and the other one if the newest body is unreadable.
 *
 * The store knows nothing about what the body means: the profile says which lengths it accepts and checks
 * (and may upgrade in place) a body that passed the CRC.
 */
#include <stdint.h>

#define APP_CONFIG_STORE_HDR_SIZE 256UL /* one page; the body starts after it */

typedef struct {
  uint32_t magic;
  uint32_t slot_a;
  uint32_t slot_b;
  uint32_t span;                                   /* bytes per slot, a multiple of the 4 KB sector */
  uint32_t body_size;                              /* size of the caller's body buffer */
  uint8_t (*length_ok)(uint32_t length);           /* body lengths this profile can read */
  uint8_t (*body_ok)(void *body, uint32_t length); /* after the CRC: valid? (may upgrade in place) */
  const char *log_tag;                             /* e.g. "[CONFIG][FLASH]" */
} app_config_store_t;

/* CRC-32 (IEEE, reflected) continued from crc; start with 0xFFFFFFFF and invert the result. */
uint32_t app_crc32_update(uint32_t crc, const void *data, uint32_t len);

/* Loads the newest valid body into body (body_size bytes, zero-filled past the stored length). */
uint8_t app_config_store_load(const app_config_store_t *store, void *flash, void *body);
/* Saves length bytes of body to the older slot. Returns 1 once the new header reads back. */
uint8_t app_config_store_save(const app_config_store_t *store, void *flash, const void *body, uint32_t length);

#endif
