#include <stdbool.h>
#include "../include/fm1_bsp.h"

#if defined(PICORB_VM_MRUBYC)

#include "mrubyc/fm1_bsp.c"

#else

/* Only FemtoRuby (mruby/c) is ported to the FM-1 so far. The mruby VM binding (src/mruby/) comes
 * with a PicoRuby (mruby VM) port. */
#error "picoruby-fm1-bsp: only the mruby/c VM (FemtoRuby) is supported yet"

#endif
