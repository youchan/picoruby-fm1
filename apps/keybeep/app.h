/* SPDX-License-Identifier: MPL-2.0 */
/* KEYBEEP: fm1-base's platform contract (plat.h), at its smallest. This header is the app's half of it
 * (device/unity.c, host/plat_host.c). */
#pragma once
#include <stdint.h>
#include "plat.h"

#define APP_NAME "KEYBEEP"
#define APP_SPLASH_RGB RGB(90, 220, 170)
#define APP_BLOCK 256u                   /* frames per audio block: 5.8 ms at 44.1 kHz */

enum { OBJ_PANEL, OBJ_NOBJ };            /* the store: only the panel calibration (the platform's) */
#define APP_STORE_MAP {0xDC000u}

/* the contract: the platform calls these */
void app_init(void);
void app_render(int32_t *lr, uint32_t n, uint32_t master_q12);
void app_panic(void);
void app_ui_init(void);
void app_frame(void);
void app_input_only(void);
void app_say(const char *a, const char *b);
