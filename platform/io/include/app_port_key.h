#ifndef APP_PORT_KEY_H
#define APP_PORT_KEY_H

#include <stdint.h>

/* Channel number of a port key: "RO_2" with prefix "RO_" gives 2. Strict: 1 to 99, no leading zero, nothing after;
 * anything else gives 0. Port keys are part of the device contract (cloud configuration and commands). */
uint8_t app_port_number(const char *port_key, const char *prefix);

#endif /* APP_PORT_KEY_H */
