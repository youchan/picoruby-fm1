/* SPDX-License-Identifier: MIT */
/* picoruby-psg's port on the FM-1: PicoRuby's PSG engine (ports/common/psg.c, unchanged) rendered
 * straight into FM1::Audio's block, from the audio interrupt. Compiled by port/femtoruby/build.sh,
 * with picoruby-psg's include/ and picoruby-fm1-bsp's include/.
 *
 * What PicoRuby's RP2040 port does with core 1, a 22.05 kHz timer and a 1 ms timer, this does in
 * fm1-bsp's render function (the audio interrupt, priority 3), one block at a time:
 *
 *   - one PSG sample per two output frames: the engine is built for SAMPLE_RATE 22050 and the FM-1
 *     plays 24 MHz / 544 = 44117.647 Hz, so it runs at 22058.8 Hz, 0.7 cent sharp (no one hears it);
 *   - the 1 ms tick (queued packets, LFO) by the frames played: a frame is 544 ticks of 24 MHz, a ms
 *     is 24000 of them;
 *   - the engine's unsigned 12-bit output (silence is 0, not mid-scale) through a DC blocker into
 *     signed Q23, so a note starts and stops without a jump of the whole speaker cone.
 *
 * Ruby and the interrupt share the packet ring and the PSG state. One core: interrupts off is the
 * lock, and the interrupt itself needs none (Ruby can't run while it does). */
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#include "psg.h"
#include "fm1_bsp.h"

/* port/femtoruby/main.c's, interrupts off / on with its nesting count (picoruby-machine's hal.h
 * calls them mrbc_hal_* under the mruby/c VM; no VM headers here) */
void mrbc_hal_disable_irq(void);
void mrbc_hal_enable_irq(void);

#define TICKS_PER_FRAME 544u            /* FM1_AUDIO_RATE_DEN: 24 MHz ticks a frame */
#define TICKS_PER_MS    24000u
#define DC_SHIFT        9               /* the DC blocker's pole, 1 - 2^-9: ~7 Hz at 22 kHz */

static volatile bool in_render;
static volatile uint32_t g_tick_ms;     /* ms since the last packet was taken */
static uint32_t tick_acc;               /* 24 MHz ticks toward the next ms */
static int32_t dc_x[2], dc_y[2];        /* the DC blocker's last input and output, L and R */
static const char *board_error;

psg_cs_token_t PSG_enter_critical(void)
{
    if (in_render)
        return 0;
    mrbc_hal_disable_irq();
    return 1;
}

void PSG_exit_critical(psg_cs_token_t token)
{
    if (token)
        mrbc_hal_enable_irq();
}

/* as PicoRuby's ports/rp2040/psg_port.c: a packet's tick is its delay after the one before it */
static void process_packets(void)
{
    psg_packet_t pkt;
    while (PSG_rb_peek(&pkt)) {
        if (0 < (int32_t)(pkt.tick - g_tick_ms))
            return;
        g_tick_ms -= pkt.tick;
        PSG_rb_pop();
        PSG_process_packet(&pkt);
    }
    g_tick_ms = 0;
}

static int32_t dc_block(int ch, uint32_t x12)
{
    int32_t x = (int32_t)x12 << 11;     /* 0..4095 -> 0..~Q23 full scale */
    int32_t y = x - dc_x[ch] + dc_y[ch] - (dc_y[ch] >> DC_SHIFT);
    dc_x[ch] = x;
    dc_y[ch] = y;
    y >>= 1;                            /* a square swings both ways about its mean: half for that */
    if (y > 8388607)
        y = 8388607;
    if (y < -8388608)
        y = -8388608;
    return y;
}

/* fm1-bsp's render function: frames stereo frames into dst, in the audio interrupt */
static void psg_render(int32_t *dst, uint32_t frames, void *user)
{
    (void)user;
    in_render = true;
    for (uint32_t i = 0; i + 1 < frames; i += 2) {
        tick_acc += 2u * TICKS_PER_FRAME;
        if (tick_acc >= TICKS_PER_MS) {
            tick_acc -= TICKS_PER_MS;
            g_tick_ms++;
            process_packets();
            PSG_tick_1ms();
        }
        uint32_t s;
        PSG_render_block(&s, 1);
        int32_t l = dc_block(0, s >> 16);
        int32_t r = dc_block(1, s & 0xFFFFu);
        dst[0] = l; dst[1] = r;         /* the same sample twice: 22 kHz -> 44 kHz */
        dst[2] = l; dst[3] = r;
        dst += 4;
    }
    if (frames & 1u) {                  /* fm1-bsp's blocks are even; never here */
        dst[0] = dst[1] = 0;
    }
    in_render = false;
}

static void drv_init(uint8_t p1, uint8_t p2)
{
    (void)p1;
    (void)p2;
}

/* the render function in, and the audio out started if nothing started it yet (FM1::Audio.start
 * first sets another block size: then that one plays) */
static void drv_start(void)
{
    board_error = NULL;
    dc_x[0] = dc_x[1] = dc_y[0] = dc_y[1] = 0;
    FM1_audio_set_render(psg_render, NULL);
    if (!FM1_audio_running_q()) {
        int rc = FM1_audio_start(FM1_AUDIO_BLOCK_DEFAULT);
        if (rc != 0) {
            FM1_audio_set_render(NULL, NULL);
            board_error = FM1_audio_strerror(rc);
        }
    }
}

/* silence; the audio out itself stays on (FM1::Audio.stop turns it off) */
static void drv_stop(void)
{
    FM1_audio_set_render(NULL, NULL);
}

static void drv_write(uint16_t l, uint16_t r)
{
    (void)l;
    (void)r;
}

const psg_output_api_t psg_drv_board = {
    .init = drv_init,
    .start = drv_start,
    .stop = drv_stop,
    .write = drv_write,
    .write_buffer = NULL,
};

const char *PSG_board_error(void)
{
    return board_error;
}

void PSG_tick_start_core1(uint8_t p1, uint8_t p2)
{
    g_tick_ms = 0;
    tick_acc = 0;
    if (psg_drv) {
        psg_drv->init(p1, p2);
        psg_drv->start();
    }
}

void PSG_tick_stop_core1(void)
{
    if (psg_drv) {
        psg_drv->stop();
        psg_drv = NULL;
    }
}
