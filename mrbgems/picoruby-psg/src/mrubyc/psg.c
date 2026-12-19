/*
 * picoruby-psg's mruby/c binding: PicoRuby's src/mruby/psg.c, method for method, on the mruby/c API.
 *
 * Differences from the mruby binding:
 *   - the packet ring is a static array, not mrb_malloc'd (mruby/c has no per-VM allocator to hand
 *     it back to, and 3 KB is cheap);
 *   - keyword arguments arrive as one Hash after the positional ones, at v[argc + 1] (argc does not
 *     count it), the way mruby/c passes them to C methods;
 *   - one output driver: Driver.select_board, the board's own audio out, which the port provides
 *     (psg_drv_board). PicoRuby's select_pwm / select_mcp4922 drive RP2040 pins.
 */

#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <math.h>

#include <mrubyc.h>
#include "psg.h"

/* The port's output (ports/<board>/): the board's audio out, and why starting it failed (NULL: it
 * didn't). */
extern const psg_output_api_t psg_drv_board;
const char *PSG_board_error(void);

static psg_packet_t psg_packet_buf[PSG_PACKET_QUEUE_LEN];

/* ------------------------------------------------------------------ tuning (as src/mruby/psg.c) --- */

#define PSG_PERIOD_Q8_SCALE 256.0
#define PSG_TONE_K ((double)CHIP_CLOCK / 32.0)
#define PSG_DRUM_CHANNEL 9

static uint32_t psg_period_q8[128];
static double psg_a4_frequency = 440.0;

static const uint16_t psg_just_major_num[12] = { 1, 16, 9, 6, 5, 4, 45, 3, 8, 5, 9, 15 };
static const uint16_t psg_just_major_den[12] = { 1, 15, 8, 5, 4, 3, 32, 2, 5, 3, 5, 8 };
static const uint16_t psg_just_minor_num[12] = { 1, 16, 10, 6, 5, 4, 64, 3, 8, 5, 9, 15 };
static const uint16_t psg_just_minor_den[12] = { 1, 15, 9, 5, 4, 3, 45, 2, 5, 3, 5, 8 };

static double
psg_equal_frequency(double note, double a4_frequency)
{
  return a4_frequency * pow(2.0, (note - 69.0) / 12.0);
}

static uint32_t
psg_period_q8_from_frequency(double frequency)
{
  return (uint32_t)((PSG_TONE_K / frequency) * PSG_PERIOD_Q8_SCALE + 0.5);
}

static void
psg_build_equal_tuning(double a4_frequency)
{
  for (int note = 0; note < 128; note++) {
    psg_period_q8[note] = psg_period_q8_from_frequency(psg_equal_frequency((double)note, a4_frequency));
  }
}

static void
psg_build_just_tuning(int tonic, bool minor, double a4_frequency)
{
  const uint16_t *num = minor ? psg_just_minor_num : psg_just_major_num;
  const uint16_t *den = minor ? psg_just_minor_den : psg_just_major_den;
  int tonic_note = 60 + tonic;
  double tonic_frequency = psg_equal_frequency((double)tonic_note, a4_frequency);

  for (int note = 0; note < 128; note++) {
    int diff = note - tonic_note;
    int degree = diff % 12;
    if (degree < 0) {
      degree += 12;
    }
    int octave = (diff - degree) / 12;
    double ratio = (double)num[degree] / (double)den[degree];
    double frequency = tonic_frequency * ratio * pow(2.0, (double)octave);
    psg_period_q8[note] = psg_period_q8_from_frequency(frequency);
  }
}

/* :just_<key>_<major|minor> -> the tonic's pitch class and minor; false for anything else.
 * Names as src/mruby/psg.c's PSG_MATCH_TUNING list: c, c_sharp, d_flat, ... b. */
static bool
psg_parse_just_tuning(const char *name, int *tonic, bool *minor)
{
  static const struct { const char *key; int pc; } keys[] = {
    { "c_sharp", 1 }, { "d_flat", 1 }, { "d_sharp", 3 }, { "e_flat", 3 }, { "f_sharp", 6 },
    { "g_flat", 6 }, { "g_sharp", 8 }, { "a_flat", 8 }, { "a_sharp", 10 }, { "b_flat", 10 },
    { "c", 0 }, { "d", 2 }, { "e", 4 }, { "f", 5 }, { "g", 7 }, { "a", 9 }, { "b", 11 },
  };
  if (strncmp(name, "just_", 5) != 0) {
    return false;
  }
  name += 5;
  for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++) {
    size_t n = strlen(keys[i].key);
    if (strncmp(name, keys[i].key, n) != 0 || name[n] != '_') {
      continue;
    }
    if (strcmp(name + n + 1, "major") == 0) {
      *minor = false;
    } else if (strcmp(name + n + 1, "minor") == 0) {
      *minor = true;
    } else {
      return false;
    }
    *tonic = keys[i].pc;
    return true;
  }
  return false;
}

/* a keyword argument from the trailing Hash, or MRBC_TT_EMPTY when it isn't there */
static mrbc_value
psg_kwarg(mrbc_value *hash, const char *name)
{
  mrbc_value key = mrbc_symbol_value(mrbc_str_to_symid(name));
  if (hash == NULL || hash->tt != MRBC_TT_HASH) {
    mrbc_value none = { .tt = MRBC_TT_EMPTY };
    return none;
  }
  return mrbc_hash_get(hash, &key);
}

static bool
psg_number(mrbc_value *v, double *out)
{
  if (v->tt == MRBC_TT_INTEGER) {
    *out = (double)v->i;
    return true;
  }
#if MRBC_USE_FLOAT
  if (v->tt == MRBC_TT_FLOAT) {
    *out = v->d;
    return true;
  }
#endif
  return false;
}

/* PSG.set_tuning(tuning = :equal, pitch: 440) -> tuning */
static void
c_psg_set_tuning(mrbc_vm *vm, mrbc_value *v, int argc)
{
  mrbc_value *kw = v[argc + 1].tt == MRBC_TT_HASH ? &v[argc + 1] : NULL;   /* keywords: after the positionals */
  int positional = argc;
  mrbc_sym tuning = mrbc_str_to_symid("equal");
  double a4_frequency = 440.0;
  int tonic = 0;
  bool minor = false;

  if (1 < positional) {
    mrbc_raise(vm, MRBC_CLASS(ArgumentError), "wrong number of arguments (expected 0..1)");
    return;
  }
  if (positional == 1) {
    if (v[1].tt != MRBC_TT_SYMBOL) {
      mrbc_raise(vm, MRBC_CLASS(TypeError), "tuning must be a Symbol");
      return;
    }
    tuning = v[1].sym_id;
  }
  mrbc_value pitch = psg_kwarg(kw, "pitch");
  if (pitch.tt != MRBC_TT_EMPTY && pitch.tt != MRBC_TT_NIL && !psg_number(&pitch, &a4_frequency)) {
    mrbc_raise(vm, MRBC_CLASS(TypeError), "pitch must be a number");
    return;
  }
  if (a4_frequency <= 0.0) {
    mrbc_raise(vm, MRBC_CLASS(ArgumentError), "Invalid PSG tuning pitch");
    return;
  }

  const char *name = mrbc_symid_to_str(tuning);
  if (strcmp(name, "equal") == 0) {
    psg_a4_frequency = a4_frequency;
    psg_build_equal_tuning(psg_a4_frequency);
  } else if (psg_parse_just_tuning(name, &tonic, &minor)) {
    psg_a4_frequency = a4_frequency;
    psg_build_just_tuning(tonic, minor, psg_a4_frequency);
  } else {
    mrbc_raisef(vm, MRBC_CLASS(ArgumentError), "Unsupported PSG tuning: %s", name);
    return;
  }
  SET_RETURN(mrbc_symbol_value(tuning));
}

/* PSG.note_to_period(note, round: true) -> Integer */
static void
c_psg_note_to_period(mrbc_vm *vm, mrbc_value *v, int argc)
{
  mrbc_value *kw = v[argc + 1].tt == MRBC_TT_HASH ? &v[argc + 1] : NULL;   /* keywords: after the positionals */
  int positional = argc;
  double note;

  if (positional != 1) {
    mrbc_raise(vm, MRBC_CLASS(ArgumentError), "wrong number of arguments (expected 1)");
    return;
  }
  if (!psg_number(&v[1], &note)) {
    mrbc_raise(vm, MRBC_CLASS(TypeError), "note must be a number");
    return;
  }
  mrbc_value r = psg_kwarg(kw, "round");
  bool round = !(r.tt == MRBC_TT_FALSE || r.tt == MRBC_TT_NIL);   /* default (absent): true */

  if (0.0 <= note && note <= 127.0) {
    int index = (int)note;
    uint32_t period_q8 = psg_period_q8[index];
    if (note != (double)index && index < 127) {
      period_q8 = (uint32_t)((int32_t)period_q8 +
                             (int32_t)(((int32_t)psg_period_q8[index + 1] - (int32_t)period_q8) * (note - (double)index)));
    }
    SET_INT_RETURN(round ? (period_q8 + 128) >> 8 : period_q8 >> 8);
    return;
  }

  double period = PSG_TONE_K / psg_equal_frequency(note, psg_a4_frequency);
  if (round) {
    period += 0.5;
  }
  SET_INT_RETURN((mrbc_int_t)period);
}

/* ------------------------------------------------------------------------------ PSG::Driver --- */

/* the Integer arguments v[1..n], checked; false (and raised) when one isn't */
static bool
psg_int_args(mrbc_vm *vm, mrbc_value *v, int argc, int min, int max)
{
  if (argc < min || max < argc) {
    mrbc_raisef(vm, MRBC_CLASS(ArgumentError), "wrong number of arguments (given %d, expected %d..%d)",
                argc, min, max);
    return false;
  }
  for (int i = 1; i <= argc; i++) {
    if (v[i].tt != MRBC_TT_INTEGER) {
      mrbc_raise(vm, MRBC_CLASS(TypeError), "PSG::Driver takes Integers");
      return false;
    }
  }
  return true;
}

static void
psg_push(mrbc_value *v, const psg_packet_t *p)
{
  if (PSG_rb_push(p)) {
    SET_TRUE_RETURN();
  } else {
    SET_FALSE_RETURN();
  }
}

/* send_reg(reg, val, tick_delay = 0) -> pushed? */
static void
c_driver_send_reg(mrbc_vm *vm, mrbc_value *v, int argc)
{
  if (!psg_int_args(vm, v, argc, 2, 3)) return;
  psg_packet_t p = {
    .tick = argc == 3 ? (uint32_t)GET_INT_ARG(3) : 0,
    .op   = PSG_PKT_REG_WRITE,
    .reg  = (uint8_t)GET_INT_ARG(1),
    .val  = (uint8_t)GET_INT_ARG(2),
  };
  psg_push(v, &p);
}

/* voice_write(voice, tone_period, noise_period, volume, mixer_flags) -> pushed? */
static void
c_driver_voice_write(mrbc_vm *vm, mrbc_value *v, int argc)
{
  if (!psg_int_args(vm, v, argc, 5, 5)) return;
  mrbc_int_t voice = GET_INT_ARG(1), tone_period = GET_INT_ARG(2), noise_period = GET_INT_ARG(3);
  mrbc_int_t volume = GET_INT_ARG(4), mixer_flags = GET_INT_ARG(5);
  if (voice < 0 || 2 < voice ||
      tone_period < 0 || 0x0FFF < tone_period ||
      noise_period < 0 || 31 < noise_period ||
      volume < 0 || 31 < volume ||
      mixer_flags < 0 || 3 < mixer_flags) {
    mrbc_raise(vm, MRBC_CLASS(ArgumentError), "Invalid PSG voice write");
    return;
  }
  psg_packet_t p = {
    .tick = 0,
    .op   = PSG_PKT_VOICE_WRITE,
    .reg  = (uint8_t)voice,
    .val  = (uint8_t)volume,
    .arg  = (uint8_t)(((mixer_flags & 0x03) << 6) | (noise_period & 0x1F)),
    .aux  = (uint16_t)tone_period,
  };
  psg_push(v, &p);
}

static void
reset_psg(void)
{
  psg_cs_token_t t = PSG_enter_critical();
  rb.buf = psg_packet_buf;
  rb.head = 0;
  rb.tail = 0;
  memset(&psg, 0, sizeof(psg));
  psg.noise_shift = 0x1FFFF;
  psg.r.volume[0] = psg.r.volume[1] = psg.r.volume[2] = 15; // max volume. no envelope
  psg.r.mixer = 0x38; // all noise off, all tone on
  psg.mute_mask = 0x07; // all tracks muted. The driver must unmute first!
  psg.pan[0] = psg.pan[1] = psg.pan[2] = 8; // center pan
  PSG_exit_critical(t);
}

/* Driver.select_board -> nil: the board's audio out, started; RuntimeError when it can't start */
static void
c_driver_s_select_board(mrbc_vm *vm, mrbc_value *v, int argc)
{
  PSG_tick_stop_core1();
  reset_psg();
  psg_drv = &psg_drv_board;
  PSG_tick_start_core1(0, 0);
  const char *err = PSG_board_error();
  if (err) {
    PSG_tick_stop_core1();
    mrbc_raisef(vm, MRBC_CLASS(RuntimeError), "PSG: the audio out did not start: %s", err);
    return;
  }
  SET_NIL_RETURN();
}

static void
c_driver_buffer_empty_p(mrbc_vm *vm, mrbc_value *v, int argc)
{
  if (rb.head == rb.tail) {
    SET_TRUE_RETURN();
  } else {
    SET_FALSE_RETURN();
  }
}

static void
c_driver_buffer_flush(mrbc_vm *vm, mrbc_value *v, int argc)
{
  psg_cs_token_t t = PSG_enter_critical();
  rb.head = rb.tail;
  PSG_exit_critical(t);
  SET_NIL_RETURN();
}

static void
c_driver_deinit(mrbc_vm *vm, mrbc_value *v, int argc)
{
  PSG_tick_stop_core1();
  psg_cs_token_t t = PSG_enter_critical();
  rb.buf = NULL;
  rb.head = rb.tail = 0;
  PSG_exit_critical(t);
  SET_NIL_RETURN();
}

/* set_lfo(tr, depth (cent), rate (0.1 Hz), tick_delay = 0) -> pushed? */
static void
c_driver_set_lfo(mrbc_vm *vm, mrbc_value *v, int argc)
{
  if (!psg_int_args(vm, v, argc, 3, 4)) return;
  psg_packet_t p = {
    .tick = argc == 4 ? (uint32_t)GET_INT_ARG(4) : 0,
    .op   = PSG_PKT_LFO_SET,
    .reg  = (uint8_t)GET_INT_ARG(1),
    .val  = (uint8_t)GET_INT_ARG(2),
    .arg  = (uint8_t)GET_INT_ARG(3),
  };
  psg_push(v, &p);
}

/* set_pan(tr, pan (0..15), tick_delay = 0) -> pushed? */
static void
c_driver_set_pan(mrbc_vm *vm, mrbc_value *v, int argc)
{
  if (!psg_int_args(vm, v, argc, 2, 3)) return;
  mrbc_int_t tr = GET_INT_ARG(1), pan = GET_INT_ARG(2);
  if (tr < 0 || tr > 2 || pan < 0 || pan > 15) {
    mrbc_raisef(vm, MRBC_CLASS(ArgumentError), "Invalid track or pan value: %d, %d", (int)tr, (int)pan);
    return;
  }
  psg_packet_t p = {
    .tick = argc == 3 ? (uint32_t)GET_INT_ARG(3) : 0,
    .op   = PSG_PKT_PAN_SET,
    .reg  = (uint8_t)tr,
    .val  = (uint8_t)pan,
  };
  psg_push(v, &p);
}

/* the shared shape of set_timbre / set_legato / mute: (tr, value, tick_delay = 0) */
static void
psg_track_packet(mrbc_vm *vm, mrbc_value *v, int argc, psg_opcode_t op, bool check_track)
{
  if (!psg_int_args(vm, v, argc, 2, 3)) return;
  mrbc_int_t tr = GET_INT_ARG(1);
  if (check_track && (tr < 0 || 2 < tr)) {
    mrbc_raisef(vm, MRBC_CLASS(ArgumentError), "Invalid track: %d (0-2 expected)", (int)tr);
    return;
  }
  psg_packet_t p = {
    .tick = argc == 3 ? (uint32_t)GET_INT_ARG(3) : 0,
    .op   = (uint8_t)op,
    .reg  = (uint8_t)tr,
    .val  = (uint8_t)GET_INT_ARG(2),
  };
  psg_push(v, &p);
}

static void
c_driver_set_timbre(mrbc_vm *vm, mrbc_value *v, int argc)
{
  psg_track_packet(vm, v, argc, PSG_PKT_TIMBRE_SET, true);
}

static void
c_driver_set_legato(mrbc_vm *vm, mrbc_value *v, int argc)
{
  psg_track_packet(vm, v, argc, PSG_PKT_LEGATO_SET, true);
}

static void
c_driver_mute(mrbc_vm *vm, mrbc_value *v, int argc)
{
  psg_track_packet(vm, v, argc, PSG_PKT_CH_MUTE, false);
}

/* write_reg_direct(reg, val): bypasses the ring buffer */
static void
c_driver_write_reg_direct(mrbc_vm *vm, mrbc_value *v, int argc)
{
  if (!psg_int_args(vm, v, argc, 2, 2)) return;
  PSG_write_reg((uint8_t)GET_INT_ARG(1), (uint8_t)GET_INT_ARG(2));
  SET_NIL_RETURN();
}

/* mute_direct(tr, flag): bypasses the ring buffer */
static void
c_driver_mute_direct(mrbc_vm *vm, mrbc_value *v, int argc)
{
  if (!psg_int_args(vm, v, argc, 2, 2)) return;
  mrbc_int_t tr = GET_INT_ARG(1);
  if (tr < 0 || 2 < tr) {
    mrbc_raisef(vm, MRBC_CLASS(ArgumentError), "Invalid track: %d (0-2 expected)", (int)tr);
    return;
  }
  psg_cs_token_t t = PSG_enter_critical();
  if (GET_INT_ARG(2)) psg.mute_mask |=  (1u << tr);
  else                psg.mute_mask &= ~(1u << tr);
  PSG_exit_critical(t);
  SET_NIL_RETURN();
}

static void
psg_set_const(mrbc_class *cls, const char *name, mrbc_value value)
{
  mrbc_set_class_const(cls, mrbc_str_to_symid(name), &value);
}

static void
psg_hash_set_int(mrbc_value *hash, const char *key, mrbc_int_t value)
{
  mrbc_value k = mrbc_symbol_value(mrbc_str_to_symid(key));
  mrbc_value v = mrbc_integer_value(value);
  mrbc_hash_set(hash, &k, &v);
}

void
mrbc_psg_init(mrbc_vm *vm)
{
  mrbc_class *module_PSG = mrbc_define_module(vm, "PSG");
  mrbc_class *class_Driver = mrbc_define_class_under(vm, module_PSG, "Driver", mrbc_class_object);

  psg_build_equal_tuning(psg_a4_frequency);

  mrbc_define_method(vm, module_PSG, "note_to_period", c_psg_note_to_period);
  mrbc_define_method(vm, module_PSG, "set_tuning", c_psg_set_tuning);
  psg_set_const(module_PSG, "DRUM_CHANNEL", mrbc_integer_value(PSG_DRUM_CHANNEL));

  psg_set_const(class_Driver, "CHIP_CLOCK", mrbc_integer_value(CHIP_CLOCK));
  psg_set_const(class_Driver, "SAMPLE_RATE", mrbc_integer_value(SAMPLE_RATE));

  mrbc_value timbres = mrbc_hash_new(vm, 4);
  psg_hash_set_int(&timbres, "square", PSG_TIMBRE_SQUARE);
  psg_hash_set_int(&timbres, "triangle", PSG_TIMBRE_TRIANGLE);
  psg_hash_set_int(&timbres, "sawtooth", PSG_TIMBRE_SAWTOOTH);
  psg_hash_set_int(&timbres, "invsawtooth", PSG_TIMBRE_INVSAWTOOTH);
  psg_set_const(class_Driver, "TIMBRES", timbres);

  mrbc_define_method(vm, class_Driver, "select_board", c_driver_s_select_board);
  mrbc_define_method(vm, class_Driver, "send_reg", c_driver_send_reg);
  mrbc_define_method(vm, class_Driver, "voice_write", c_driver_voice_write);
  mrbc_define_method(vm, class_Driver, "buffer_empty?", c_driver_buffer_empty_p);
  mrbc_define_method(vm, class_Driver, "buffer_flush", c_driver_buffer_flush);
  mrbc_define_method(vm, class_Driver, "deinit", c_driver_deinit);
  mrbc_define_method(vm, class_Driver, "set_lfo", c_driver_set_lfo);
  mrbc_define_method(vm, class_Driver, "set_pan", c_driver_set_pan);
  mrbc_define_method(vm, class_Driver, "set_timbre", c_driver_set_timbre);
  mrbc_define_method(vm, class_Driver, "set_legato", c_driver_set_legato);
  mrbc_define_method(vm, class_Driver, "mute", c_driver_mute);
  mrbc_define_method(vm, class_Driver, "write_reg_direct", c_driver_write_reg_direct);
  mrbc_define_method(vm, class_Driver, "mute_direct", c_driver_mute_direct);
}
