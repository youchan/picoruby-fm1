#include <mrubyc.h>
#include "../../include/fm1_bsp.h"

static void
c_FM1_headphones_q(mrbc_vm *vm, mrbc_value *v, int argc)
{
  if (FM1_headphones_q()) {
    SET_TRUE_RETURN();
  } else {
    SET_FALSE_RETURN();
  }
}

void
mrbc_fm1_bsp_init(mrbc_vm *vm)
{
  mrbc_class *module_FM1 = mrbc_define_module(vm, "FM1");

  mrbc_define_method(vm, module_FM1, "headphones?", c_FM1_headphones_q);
}
