#ifndef VIDHYUT_METRICS_B1_V4_C_BOARD_PROFILE_H
#define VIDHYUT_METRICS_B1_V4_C_BOARD_PROFILE_H

/* The B1-V4-C pins and channel counts are the board's, not the product's: use Powerlytics' profile for
 * the same PCB, and change only what names the product. */
#include "../../../powerlytics/variants/b1-v4-c/board_profile.h"

#undef BOARD_PRODUCT_NAME
#define BOARD_PRODUCT_NAME       "vidhyut-metrics"

#endif
