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
#include "fm1_jack.h"
#include "fm1_audio.h"
#include "fm1_bsp.h"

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
    picorb_hal_disable_irq();            /* fm1_audio_init_checked: global interrupts off */
    audio_block = block_frames;          /* before the ISR can run (it may right after init) */
    audio_last = fm1_ticks();
    int rc = fm1_audio_init_checked(audio_buf, sizeof audio_buf / sizeof audio_buf[0],
                                    block_frames * FM1_AUDIO_CHANNELS, FM1_AUDIO_RATE, isr_alnk0, AUDIO_PRIO);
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
