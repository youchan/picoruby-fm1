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

/* -------------------------------------------------------------------------------- FM1::LCD --- */

/* v[1]..v[n] must all be Integers, out of argc arguments; raises and returns false otherwise */
static bool
lcd_int_args(mrbc_vm *vm, mrbc_value *v, int argc, int first, int last)
{
  if (argc < last) {
    mrbc_raise(vm, MRBC_CLASS(ArgumentError), "wrong number of arguments");
    return false;
  }
  for (int i = first; i <= last; i++) {
    if (v[i].tt != MRBC_TT_INTEGER) {
      mrbc_raise(vm, MRBC_CLASS(TypeError), "coordinates, sizes and colors must be Integers");
      return false;
    }
  }
  return true;
}

static void
lcd_return(mrbc_vm *vm, mrbc_value *v, int rc, const char *bad_arg)
{
  if (rc == FM1_LCD_ERR_ARG) {
    mrbc_raise(vm, MRBC_CLASS(ArgumentError), bad_arg);
  } else if (rc != 0) {
    mrbc_raise(vm, MRBC_CLASS(RuntimeError), "the LCD does not answer (SPI timeout)");
  } else {
    SET_NIL_RETURN();
  }
}

/* FM1::LCD.fill(x, y, w, h, color) */
static void
c_FM1_LCD_fill(mrbc_vm *vm, mrbc_value *v, int argc)
{
  if (!lcd_int_args(vm, v, argc, 1, 5)) return;
  int rc = FM1_lcd_fill(GET_INT_ARG(1), GET_INT_ARG(2), GET_INT_ARG(3), GET_INT_ARG(4),
                        (uint16_t)GET_INT_ARG(5));
  lcd_return(vm, v, rc, "");
}

/* FM1::LCD.text(x, y, str, color = 0xFFFF, bg = 0, size = 16) */
static void
c_FM1_LCD_text(mrbc_vm *vm, mrbc_value *v, int argc)
{
  if (!lcd_int_args(vm, v, argc, 1, 2)) return;
  if (argc < 3 || 6 < argc) {
    mrbc_raise(vm, MRBC_CLASS(ArgumentError), "wrong number of arguments (expected 3..6)");
    return;
  }
  if (v[3].tt != MRBC_TT_STRING) {
    mrbc_raise(vm, MRBC_CLASS(TypeError), "text must be a String");
    return;
  }
  if (!lcd_int_args(vm, v, argc, 4, argc)) return;
  int rc = FM1_lcd_text(GET_INT_ARG(1), GET_INT_ARG(2),
                        (const uint8_t *)mrbc_string_cstr(&v[3]), (uint32_t)mrbc_string_size(&v[3]),
                        4 <= argc ? (uint16_t)GET_INT_ARG(4) : 0xFFFF,
                        5 <= argc ? (uint16_t)GET_INT_ARG(5) : 0,
                        6 <= argc ? GET_INT_ARG(6) : 16);
  lcd_return(vm, v, rc, "text size must be a multiple of 12 or 16, up to 240");
}

/* FM1::LCD.image(x, y, w, h, rgb565_big_endian_string) */
static void
c_FM1_LCD_image(mrbc_vm *vm, mrbc_value *v, int argc)
{
  if (!lcd_int_args(vm, v, argc, 1, 4)) return;
  if (argc != 5 || v[5].tt != MRBC_TT_STRING) {
    mrbc_raise(vm, MRBC_CLASS(ArgumentError), "expected x, y, w, h and a String of pixels");
    return;
  }
  int rc = FM1_lcd_image(GET_INT_ARG(1), GET_INT_ARG(2), GET_INT_ARG(3), GET_INT_ARG(4),
                         (const uint8_t *)mrbc_string_cstr(&v[5]), (uint32_t)mrbc_string_size(&v[5]));
  lcd_return(vm, v, rc, "the image is shorter than w * h * 2 bytes");
}

/* FM1::LCD.__clip(x, y, w, h) -> the old clip rectangle, for __clip_restore (mrblib's LCD.clip) */
static void
c_FM1_LCD_clip(mrbc_vm *vm, mrbc_value *v, int argc)
{
  if (!lcd_int_args(vm, v, argc, 1, 4)) return;
  uint32_t old = FM1_lcd_clip(GET_INT_ARG(1), GET_INT_ARG(2), GET_INT_ARG(3), GET_INT_ARG(4));
  SET_INT_RETURN((mrbc_int_t)(int32_t)old);
}

static void
c_FM1_LCD_clip_restore(mrbc_vm *vm, mrbc_value *v, int argc)
{
  if (!lcd_int_args(vm, v, argc, 1, 1)) return;
  FM1_lcd_clip_restore((uint32_t)GET_INT_ARG(1));
  SET_NIL_RETURN();
}

/* FM1::LCD.backlight = true | false */
static void
c_FM1_LCD_set_backlight(mrbc_vm *vm, mrbc_value *v, int argc)
{
  if (argc != 1) {
    mrbc_raise(vm, MRBC_CLASS(ArgumentError), "wrong number of arguments (expected 1)");
    return;
  }
  FM1_lcd_backlight(v[1].tt != MRBC_TT_FALSE && v[1].tt != MRBC_TT_NIL);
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

  mrbc_class *module_LCD = mrbc_define_module_under(vm, module_FM1, "LCD");
  mrbc_define_method(vm, module_LCD, "fill", c_FM1_LCD_fill);
  mrbc_define_method(vm, module_LCD, "text", c_FM1_LCD_text);
  mrbc_define_method(vm, module_LCD, "image", c_FM1_LCD_image);
  mrbc_define_method(vm, module_LCD, "__clip", c_FM1_LCD_clip);
  mrbc_define_method(vm, module_LCD, "__clip_restore", c_FM1_LCD_clip_restore);
  mrbc_define_method(vm, module_LCD, "backlight=", c_FM1_LCD_set_backlight);
}
