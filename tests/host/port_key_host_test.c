/* Port keys ("DI_7", "RO_2") are what the cloud names channels with: the parser must accept exactly the keys
 * firmware 1.0.29 accepted (RO_1..RO_5 by name, DI_7 / DI_8 for counter commands) and refuse look-alikes. */
#include "app_port_key.h"

#include <stdio.h>

static int fails;
#define EXPECT(key, prefix, want) do { unsigned got = app_port_number(key, prefix); \
  if (got != (want)) { printf("FAIL %s %s: got %u want %u\n", (key) ? (key) : "NULL", prefix, got, (unsigned)(want)); fails++; } } while (0)

int main(void)
{
  EXPECT("RO_1", "RO_", 1); EXPECT("RO_2", "RO_", 2); EXPECT("RO_5", "RO_", 5); EXPECT("RO_8", "RO_", 8);
  EXPECT("DI_7", "DI_", 7); EXPECT("DI_8", "DI_", 8); EXPECT("AI_10", "AI_", 10); EXPECT("RO_99", "RO_", 99);
  EXPECT("RO_0", "RO_", 0); EXPECT("RO_01", "RO_", 0); EXPECT("RO_", "RO_", 0); EXPECT("RO_1 ", "RO_", 0);
  EXPECT("RO_1x", "RO_", 0); EXPECT("RO_100", "RO_", 0); EXPECT("ro_1", "RO_", 0); EXPECT("DI_7", "RO_", 0);
  EXPECT("RO1", "RO_", 0); EXPECT(NULL, "RO_", 0); EXPECT("RO_-1", "RO_", 0);
  printf("%s\n", fails ? "port keys FAILED" : "port keys ok");
  return fails ? 1 : 0;
}
