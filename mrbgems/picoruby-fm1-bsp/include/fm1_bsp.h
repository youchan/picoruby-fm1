/* SPDX-License-Identifier: MIT */
/* picoruby-fm1-bsp's port contract: what the VM bindings (src/) need from the board.
 *
 * Implemented by ports/fm1/fm1_bsp.c, the one translation unit that includes felucca-bsp's board
 * headers. That matters: felucca-bsp's drivers keep their state in header statics (fm1_lcd.h's row
 * buffer, fm1_input.h's scan state), so a second file including the same header would get its own,
 * separate copy of that state. Anything that needs a driver goes through a function here instead. */
#ifndef FM1_BSP_DEFINED_H_
#define FM1_BSP_DEFINED_H_

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The headphone jack's switch (felucca-bsp boards/fm1/fm1_jack.h): true with headphones plugged in.
 * The raw pin, not debounced (it bounces for ~150 ms while plugging). */
bool FM1_headphones_q(void);

#ifdef __cplusplus
}
#endif

#endif /* FM1_BSP_DEFINED_H_ */
