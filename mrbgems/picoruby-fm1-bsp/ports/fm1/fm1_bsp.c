/* SPDX-License-Identifier: MIT */
/* include/fm1_bsp.h's contract on the real FM-1, through felucca-bsp (MPL-2.0: its headers are
 * included unchanged, never copied or edited here). Compiled by the firmware build, not by
 * picoruby's rake: port/femtoruby/build.sh adds felucca-bsp's chip/ and boards/fm1/ include paths.
 *
 * Keep every felucca-bsp board header include in this one file (see include/fm1_bsp.h for why).
 * Drivers that need servicing from the timer interrupt (fm1_input.h's scan, later) get a hook
 * exported from here for port/femtoruby/main.c's fm1_timer5_irq to call. */
#include <stdbool.h>
#include <stdint.h>

#include "fm1_jack.h"
#include "fm1_bsp.h"

bool FM1_headphones_q(void)
{
    return fm1_hp_in() != 0;
}
