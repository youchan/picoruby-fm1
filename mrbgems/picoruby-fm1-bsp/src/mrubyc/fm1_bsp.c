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

/* FM1.master -> 0..1023 (the MASTER pot), nil when the converter timed out */
static void
c_FM1_master(mrbc_vm *vm, mrbc_value *v, int argc)
{
  int32_t m = FM1_master();
  if (m < 0) {
    SET_NIL_RETURN();
  } else {
    SET_INT_RETURN((mrbc_int_t)m);
  }
}

/* ------------------------------------------------------------------------------ FM1::Audio --- */

/* FM1::Audio.start(block = 256) -> true; raises RuntimeError when the output can't start */
static void
c_FM1_Audio_start(mrbc_vm *vm, mrbc_value *v, int argc)
{
  uint32_t block = FM1_AUDIO_BLOCK_DEFAULT;
  if (1 < argc) {
    mrbc_raise(vm, MRBC_CLASS(ArgumentError), "wrong number of arguments (expected 0..1)");
    return;
  }
  if (argc == 1) {
    if (v[1].tt != MRBC_TT_INTEGER) {
      mrbc_raise(vm, MRBC_CLASS(TypeError), "block must be an Integer (frames)");
      return;
    }
    if (GET_INT_ARG(1) < 0) {
      mrbc_raise(vm, MRBC_CLASS(ArgumentError), FM1_audio_strerror(-1));
      return;
    }
    block = (uint32_t)GET_INT_ARG(1);
  }
  int rc = FM1_audio_start(block);
  if (rc != 0) {
    mrbc_raise(vm, MRBC_CLASS(RuntimeError), FM1_audio_strerror(rc));
    return;
  }
  SET_TRUE_RETURN();
}

static void
c_FM1_Audio_stop(mrbc_vm *vm, mrbc_value *v, int argc)
{
  FM1_audio_stop();
  SET_NIL_RETURN();
}

static void
c_FM1_Audio_running_q(mrbc_vm *vm, mrbc_value *v, int argc)
{
  if (FM1_audio_running_q()) {
    SET_TRUE_RETURN();
  } else {
    SET_FALSE_RETURN();
  }
}

static void
c_FM1_Audio_block(mrbc_vm *vm, mrbc_value *v, int argc)
{
  SET_INT_RETURN((mrbc_int_t)FM1_audio_block());
}

static void
c_FM1_Audio_rate(mrbc_vm *vm, mrbc_value *v, int argc)
{
  SET_FLOAT_RETURN(FM1_AUDIO_RATE_HZ);
}

/* The frame count's low 31 bits (a 32-bit Integer stays non-negative): it wraps after ~13.5 hours,
 * so compare counts by difference, not by size */
static void
c_FM1_Audio_frames(mrbc_vm *vm, mrbc_value *v, int argc)
{
  SET_INT_RETURN((mrbc_int_t)(FM1_audio_frames() & 0x7FFFFFFFu));
}

static void
c_FM1_Audio_underruns(mrbc_vm *vm, mrbc_value *v, int argc)
{
  SET_INT_RETURN((mrbc_int_t)FM1_audio_underruns());
}

/* FM1::Audio.volume -> 0..1023, the output level now (the MASTER pot's, or the one set) */
static void
c_FM1_Audio_volume(mrbc_vm *vm, mrbc_value *v, int argc)
{
  SET_INT_RETURN((mrbc_int_t)FM1_audio_volume());
}

/* FM1::Audio.volume = 0..1023 (fixed) | nil (the MASTER pot again) */
static void
c_FM1_Audio_set_volume(mrbc_vm *vm, mrbc_value *v, int argc)
{
  if (argc != 1) {
    mrbc_raise(vm, MRBC_CLASS(ArgumentError), "wrong number of arguments (expected 1)");
    return;
  }
  if (v[1].tt == MRBC_TT_NIL) {
    FM1_audio_set_volume(-1);
  } else if (v[1].tt == MRBC_TT_INTEGER && 0 <= GET_INT_ARG(1) && GET_INT_ARG(1) <= 1023) {
    FM1_audio_set_volume((int32_t)GET_INT_ARG(1));
  } else {
    mrbc_raise(vm, MRBC_CLASS(ArgumentError), "volume must be 0..1023, or nil for the MASTER knob");
    return;
  }
  v[0] = v[1];
}

void
mrbc_fm1_bsp_init(mrbc_vm *vm)
{
  mrbc_class *module_FM1 = mrbc_define_module(vm, "FM1");

  mrbc_define_method(vm, module_FM1, "headphones?", c_FM1_headphones_q);
  mrbc_define_method(vm, module_FM1, "master", c_FM1_master);

  mrbc_class *module_Audio = mrbc_define_module_under(vm, module_FM1, "Audio");
  mrbc_define_method(vm, module_Audio, "start", c_FM1_Audio_start);
  mrbc_define_method(vm, module_Audio, "stop", c_FM1_Audio_stop);
  mrbc_define_method(vm, module_Audio, "running?", c_FM1_Audio_running_q);
  mrbc_define_method(vm, module_Audio, "block", c_FM1_Audio_block);
  mrbc_define_method(vm, module_Audio, "rate", c_FM1_Audio_rate);
  mrbc_define_method(vm, module_Audio, "frames", c_FM1_Audio_frames);
  mrbc_define_method(vm, module_Audio, "underruns", c_FM1_Audio_underruns);
  mrbc_define_method(vm, module_Audio, "volume", c_FM1_Audio_volume);
  mrbc_define_method(vm, module_Audio, "volume=", c_FM1_Audio_set_volume);
}
