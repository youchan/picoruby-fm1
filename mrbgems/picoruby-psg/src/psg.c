#if defined(PICORB_VM_MRUBYC)

#include "mrubyc/psg.c"

#else

/* The mruby VM has PicoRuby's own picoruby-psg (vendor/picoruby/mrbgems/picoruby-psg). */
#error "this picoruby-psg is the mruby/c VM's (FemtoRuby): use PicoRuby's picoruby-psg with the mruby VM"

#endif
