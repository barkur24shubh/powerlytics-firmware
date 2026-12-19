#ifndef VIDHYUT_METRICS_B1_V4_C_MODBUS_BOARD_PROFILE_H
#define VIDHYUT_METRICS_B1_V4_C_MODBUS_BOARD_PROFILE_H

/* Same PCB as Powerlytics B1-V4-C: its pins are the board's. Only the product and variant names change here; which
 * channels are points is the IO_POINTS feature (off in this variant, see variant.cmake). */
#include "../../../powerlytics/variants/b1-v4-c/board_profile.h"

#undef BOARD_PRODUCT_NAME
#define BOARD_PRODUCT_NAME       "vidhyut-metrics"
#undef BOARD_VARIANT_NAME
#define BOARD_VARIANT_NAME       "b1-v4-c-modbus"

#endif
