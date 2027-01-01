/* SPDX-License-Identifier: MIT */
/* include/fm1_bsp.h's contract on the real FM-1, through felucca-bsp (MPL-2.0: its headers are
 * included unchanged, never copied or edited here). Compiled by the firmware build, not by
 * picoruby's rake: port/femtoruby/build.sh adds felucca-bsp's chip/ and boards/fm1/ include paths.
 *
 * Keep every felucca-bsp board header include in this one file (see include/fm1_bsp.h for why).
 * Drivers that need servicing from an interrupt get their handler here: fm1_alnk0_irq (audio) is
 * defined below, and fm1_input.h's scan will get a hook for port/femtoruby/main.c's fm1_timer5_irq. */
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

/* fm1_irq.h defines the crash record and fm1_fault_c in one unit only: port/femtoruby/main.c's.
 * Here (a second unit) it only declares them. */
#define FM1_IRQ_DEFS 0
#include "fm1_time.h"
#include "fm1_irq.h"
#include "fm1_guard.h"                   /* the vector table's write lock, around the audio attach */
#include "fm1_jack.h"
#include "fm1_audio.h"
#include "fm1_adc.h"
#include "fm1_lcd.h"
#include "fm1_bsp.h"
#include "lcd_draw.h"

/* port/femtoruby/main.c's picorb_hal_disable_irq/enable_irq: interrupts off/on with its nesting
 * count, so a start/stop from Ruby (where interrupts are on) leaves them the way it found them.
 * Under the mruby/c VM, picoruby-machine's hal.h renames them to mrbc_hal_* (this file doesn't
 * include hal.h: no VM headers here). */
void mrbc_hal_disable_irq(void);
void mrbc_hal_enable_irq(void);
#define picorb_hal_disable_irq mrbc_hal_disable_irq
#define picorb_hal_enable_irq mrbc_hal_enable_irq

bool FM1_headphones_q(void)
{
    return fm1_hp_in() != 0;
}

/* ------------------------------------------------------------------------------------ Audio --- */
#define AUDIO_PRIO 3u                    /* as fm1-base runs it (tools/stack_depth.py "audio (3)") */

extern void isr_alnk0(void);             /* chip/fm1_isr.S: saves the registers, calls fm1_alnk0_irq */

static int32_t audio_buf[2u * FM1_AUDIO_BLOCK_MAX * FM1_AUDIO_CHANNELS] __attribute__((aligned(4)));
static volatile uint32_t audio_block;    /* frames a block; 0: stopped */
static fm1_audio_render_fn volatile audio_fn;
static void *volatile audio_user;
static volatile uint64_t audio_frames;
static volatile uint32_t audio_underruns;
static uint32_t audio_last;              /* fm1_ticks() at the last block (24 MHz) */

/* The output level: the MASTER pot, as fm1-base sets it (device/main_fm1.c, include/fm1b_config.h's
 * APP_GAIN): the 10-bit reading smoothed (knob, x16: a block's step is 1/8 of the way), its position
 * 0..4092 squared into a Q12 gain, slid frame by frame across each block from the last block's gain
 * so a turn of the knob doesn't click. FM1_audio_set_volume fixes the position instead (-1: the pot
 * again). The audio interrupt owns the converter while it runs: one conversion a block, started
 * after the render and taken at the next block (fm1_input.h's key scan would own it too: when it
 * comes, the pot's reading must come from the scan, as fm1-base does). */
static volatile uint16_t master_raw;     /* the pot's last reading, 0..1023 */
static volatile int32_t audio_volume = -1;
static volatile int32_t knob;            /* the position x16, smoothed */
static uint32_t gain_last;               /* Q12, at the last block's end */
static bool adc_busy;

static uint32_t master_gain(void)
{
    uint32_t pos = (uint32_t)knob / 4u;  /* 0..4092 */
    return pos * pos >> 12;              /* 0..~4088 */
}

/* the block's frames scaled by the level, slid from gain_last to this block's */
static void master_apply(int32_t *dst, uint32_t frames)
{
    int32_t v = audio_volume;
    if (adc_busy && fm1_adc_done()) {
        master_raw = (uint16_t)fm1_adc_take();
        adc_busy = false;
    }
    if (!adc_busy) {
        fm1_adc_start(FM1_ADC_MASTER, FM1_ADC_CON_SDK);
        adc_busy = true;
    }
    int32_t target = (v >= 0 ? v : (int32_t)master_raw) * 16;
    knob += (target - knob) / 8;
    uint32_t g = master_gain();

    int32_t step = (((int32_t)g - (int32_t)gain_last) << 8) / (int32_t)frames;   /* Q8 per frame */
    int32_t gq = (int32_t)gain_last << 8;
    for (uint32_t i = 0; i < frames; i++) {
        gq += step;
        int32_t gi = gq >> 8;            /* 0..4096 */
        dst[0] = (dst[0] >> 5) * gi >> 7;    /* Q23 x Q12 in 32 bits: 18 x 13 bits, then back to Q23 */
        dst[1] = (dst[1] >> 5) * gi >> 7;
        dst += 2;
    }
    gain_last = g;
}

void fm1_alnk0_irq(void)                 /* not static: isr_alnk0 calls it by name */
{
    uint8_t p = fm1_audio_pending();
    fm1_audio_ack_aux(p);
    if (!(p & FM1_AUDIO_HALF))
        return;
    uint32_t frames = audio_block;
    uint32_t half = fm1_audio_free_half();
    int32_t *dst = audio_buf + half * frames * FM1_AUDIO_CHANNELS;

    /* felucca-bsp counts nothing: a late block just replays. Two signs of one, neither complete
     * (docs/BOARD_IO.md): the gap since the last block is well over one block's time (a frame is
     * exactly FM1_AUDIO_RATE_DEN = 544 ticks of the 24 MHz TIMER4), or the DMA moved into the
     * half being written while it was rendered. */
    uint32_t now = fm1_ticks();
    uint32_t period = frames * FM1_AUDIO_RATE_DEN;
    if (now - audio_last > period + period / 2u)
        audio_underruns++;
    audio_last = now;

    fm1_audio_render_fn fn = audio_fn;
    void *user = audio_user;
    if (fn) {
        fn(dst, frames, user);
    } else {
        for (uint32_t i = 0; i < frames * FM1_AUDIO_CHANNELS; i++)
            dst[i] = 0;
    }
    master_apply(dst, frames);
    if (fm1_audio_free_half() != half)
        audio_underruns++;
    audio_frames += frames;
    fm1_audio_ack_half();
}

int FM1_audio_start(uint32_t block_frames)
{
    if (block_frames < FM1_AUDIO_BLOCK_MIN || block_frames > FM1_AUDIO_BLOCK_MAX || (block_frames & 1u))
        return FM1_AUDIO_ERR_BUFFER;
    if (audio_block)
        return FM1_AUDIO_ERR_BUSY;
    /* the level from the first block on: the pot read now (the interrupt takes the converter over) */
    int32_t pot = FM1_master();
    knob = (audio_volume >= 0 ? audio_volume : (pot >= 0 ? pot : 0)) * 16;
    gain_last = master_gain();
    adc_busy = false;
    picorb_hal_disable_irq();            /* fm1_audio_init_checked: global interrupts off */
    audio_block = block_frames;          /* before the ISR can run (it may right after init) */
    audio_last = fm1_ticks();
    /* init attaches isr_alnk0 to vector 11, in the vector table port/femtoruby/main.c write-protects
     * at boot (fm1_guard_lock_top: 0x01C7FD50..0x01C7FFFF). A write there with the lock on is a CPU
     * exception (DBG_MSG bit 13) and a reset: open it for the attach only. fm1-emu doesn't model
     * the write limits, so this only ever failed on a real FM-1. */
    fm1_guard_unlock_top();
    int rc = fm1_audio_init_checked(audio_buf, sizeof audio_buf / sizeof audio_buf[0],
                                    block_frames * FM1_AUDIO_CHANNELS, FM1_AUDIO_RATE, isr_alnk0, AUDIO_PRIO);
    fm1_guard_lock_top();
    if (rc != FM1_AUDIO_OK)
        audio_block = 0;
    else
        audio_last = fm1_ticks();        /* init's own ~10 ms is not an underrun */
    picorb_hal_enable_irq();
    return rc;
}

const char *FM1_audio_strerror(int rc)
{
    switch (rc) {
    case FM1_AUDIO_OK: return "ok";
    case FM1_AUDIO_ERR_BUFFER: return "bad block size (32..512 frames, even)";
    case FM1_AUDIO_ERR_RATE: return "unsupported sample rate";
    case FM1_AUDIO_ERR_IRQ: return "bad interrupt setup";
    case FM1_AUDIO_ERR_BUSY: return "audio is already running";
    case FM1_AUDIO_ERR_CLOCK: return "the audio PLL is not the stock setting";
    default: return "unknown audio error";
    }
}

void FM1_audio_stop(void)
{
    picorb_hal_disable_irq();
    fm1_audio_stop();
    audio_block = 0;
    picorb_hal_enable_irq();
}

bool FM1_audio_running_q(void) { return audio_block != 0; }
uint32_t FM1_audio_block(void) { return audio_block; }

void FM1_audio_set_render(fm1_audio_render_fn fn, void *user)
{
    picorb_hal_disable_irq();            /* the ISR reads both: never a new fn with an old user */
    audio_fn = fn;
    audio_user = user;
    picorb_hal_enable_irq();
}

uint64_t FM1_audio_frames(void)
{
    picorb_hal_disable_irq();            /* 64 bits: two words the ISR updates */
    uint64_t f = audio_frames;
    picorb_hal_enable_irq();
    return f;
}

uint32_t FM1_audio_underruns(void) { return audio_underruns; }

/* ----------------------------------------------------------------------------------- MASTER --- */
static void master_adc_init(void)
{
    static bool done;
    if (!done) {
        fm1_adc_init();                  /* PB6 (the pot) and PB1 (battery) analog inputs, no pulls */
        done = true;
    }
}

int32_t FM1_master(void)
{
    if (audio_block)                     /* the audio interrupt owns the converter: its last reading */
        return master_raw;
    master_adc_init();
    int32_t v = fm1_adc_read(FM1_ADC_MASTER);
    if (v >= 0)
        master_raw = (uint16_t)v;
    return v;
}

void FM1_audio_set_volume(int32_t volume)
{
    audio_volume = volume < 0 ? -1 : (volume > 1023 ? 1023 : volume);
}

int32_t FM1_audio_volume_setting(void) { return audio_volume; }
uint32_t FM1_audio_volume(void) { return (uint32_t)knob / 16u; }

/* -------------------------------------------------------------------------------------- LCD --- */
/* (the drawing: lcd_draw.h) */
void FM1_lcd_backlight(bool on)
{
    lcd_start();                         /* its init turns the light on: not after this call */
    picorb_hal_disable_irq();            /* port A is shared (fm1_lcd_hw.h) */
    fm1_lcd_backlight(on);
    picorb_hal_enable_irq();
}
