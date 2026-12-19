#include "app_port_key.h"

#include <string.h>

uint8_t app_port_number(const char *port_key, const char *prefix)
{
    if (!port_key || !prefix) return 0U;
    size_t n = strlen(prefix);
    if (strncmp(port_key, prefix, n) != 0) return 0U;
    const char *d = port_key + n;
    if (d[0] < '1' || d[0] > '9') return 0U;
    if (d[1] == '\0') return (uint8_t)(d[0] - '0');
    if (d[1] < '0' || d[1] > '9' || d[2] != '\0') return 0U;
    return (uint8_t)((d[0] - '0') * 10 + (d[1] - '0'));
}
