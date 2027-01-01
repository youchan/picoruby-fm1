/* SPDX-License-Identifier: MIT */
/* picoruby-fm1-bsp's port contract: what the VM bindings (src/) need from the board.
 *
 * Implemented by ports/fm1/fm1_bsp.c, the one translation unit that includes felucca-bsp's board
 * headers. That matters: felucca-bsp's drivers keep their state in header statics (fm1_lcd.h's row
 * buffer, fm1_input.h's scan state), so a second file including the same header would get its own,
 * separate copy of that state. Anything that needs a driver goes through a function here instead. */
#ifndef FM1_BSP_DEFINED_H_
#define FM1_BSP_DEFINED_H_

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The headphone jack's switch (felucca-bsp boards/fm1/fm1_jack.h): true with headphones plugged in.
 * The raw pin, not debounced (it bounces for ~150 ms while plugging). */
bool FM1_headphones_q(void);

/* ------------------------------------------------------------------------------------ Audio --- */
/* Audio out (felucca-bsp boards/fm1/fm1_audio.h): the I2S codec through a double-buffered DMA.
 * This is only the output: what to play comes from a render function another gem (a synth, a
 * sample player) registers in C. Ruby only starts and stops it and reads its clock.
 *
 * Format, fixed by the hardware: stereo frames, L then R, each a signed Q23 sample in an int32_t
 * (-8388608 .. 8388607 in bits 23:0, sign-extended; NOT shifted left by 8: PCM16 * 256). Clip
 * before storing, nothing saturates after. The rate is 24 MHz / 544 = ~44117.647 Hz, not 44100. */
#define FM1_AUDIO_RATE_HZ 44117.647
#define FM1_AUDIO_BLOCK_DEFAULT 256u   /* frames a block: ~5.8 ms */
#define FM1_AUDIO_BLOCK_MIN 32u
#define FM1_AUDIO_BLOCK_MAX 512u       /* the static DMA buffer's size (2 blocks, 8 KB) */

/* Called from the audio interrupt for every block: write all `frames` stereo frames to dst
 * (2 * frames int32_t). It runs in interrupt context with the VM stopped wherever it was: no VM
 * calls, no allocation, nothing that waits. It must finish within one block (frames / 44117.647 s,
 * minus the other interrupts' share), or the DMA replays the old block (an underrun). */
typedef void (*fm1_audio_render_fn)(int32_t *dst, uint32_t frames, void *user);

/* Start the output with blocks of block_frames (FM1_AUDIO_BLOCK_MIN .. MAX, even): 0, or one of
 * felucca-bsp's FM1_AUDIO_ERR_* (< 0; FM1_AUDIO_ERR_BUFFER for a bad block size). Already running
 * is FM1_AUDIO_ERR_BUSY. Takes ~10 ms with interrupts off (the codec's start-up delays). */
int FM1_audio_start(uint32_t block_frames);
const char *FM1_audio_strerror(int rc);    /* FM1_audio_start's result, as words */
void FM1_audio_stop(void);                 /* repeatable; the DMA stops, the line goes low */
bool FM1_audio_running_q(void);
uint32_t FM1_audio_block(void);            /* frames a block while running, 0 when stopped */

/* What the output plays: fn, or silence for NULL. Takes effect from the next block; can be
 * changed while running. fn and user are swapped together (never one without the other). */
void FM1_audio_set_render(fm1_audio_render_fn fn, void *user);

uint64_t FM1_audio_frames(void);           /* frames handed to the DMA since the first start */
uint32_t FM1_audio_underruns(void);        /* blocks that were (or may have been) late */

/* The MASTER pot (felucca-bsp boards/fm1/fm1_adc.h, SARADC ch 4): 0..1023, higher is louder; -1 when
 * the converter timed out. While the audio runs, its interrupt owns the converter (one reading a
 * block) and this is that reading; otherwise it reads the pot now (a few tens of us). */
int32_t FM1_master(void);

/* The output level, applied after the render function on every block: by default the MASTER pot
 * (as fm1-base: the position smoothed and squared into the gain, slid across each block). A render
 * function writes full scale and never sees it. */
void FM1_audio_set_volume(int32_t volume); /* 0..1023 fixed (clamped); < 0: the MASTER pot again */
int32_t FM1_audio_volume_setting(void);    /* the fixed level, or -1 when the pot sets it */
uint32_t FM1_audio_volume(void);           /* the level now (smoothed), 0..1023 */

/* -------------------------------------------------------------------------------------- LCD --- */
/* The 240x240 RGB565 panel (felucca-bsp boards/fm1/fm1_lcd.h), drawn on directly: there is no
 * framebuffer (it would take 115,200 bytes, over half the VM's heap). Each call sends only its own
 * rectangle, a row at a time, and returns when the panel has it. The first one starts the panel
 * (~0.4 s) and clears it to black. Thread context only, never from an interrupt.
 *
 * Rectangles may reach outside the screen: they are cut to it and to the clip rectangle.
 * They return 0 or one of: */
#define FM1_LCD_ERR_TIMEOUT (-1)           /* SPI; the next call starts the panel over, cleared */
#define FM1_LCD_ERR_ARG (-2)               /* a bad text size, or an image shorter than w * h pixels */

int FM1_lcd_fill(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t rgb);
/* A line of fixed-width text, its cells filled with bg, so drawing over old text needs no erasing.
 * ASCII; every other byte shows as '?'. size: the height in pixels, a multiple of 16 or 12 (the width
 * is half of it). */
int FM1_lcd_text(int32_t x, int32_t y, const uint8_t *s, uint32_t len, uint16_t fg, uint16_t bg, int32_t size);
/* w * h pixels, rows top to bottom, each RGB565 with its high byte first */
int FM1_lcd_image(int32_t x, int32_t y, int32_t w, int32_t h, const uint8_t *px, uint32_t len);

/* Narrow the clip rectangle to what it shares with x, y, w, h; returns the one before, for restore */
uint32_t FM1_lcd_clip(int32_t x, int32_t y, int32_t w, int32_t h);
void FM1_lcd_clip_restore(uint32_t old);
void FM1_lcd_backlight(bool on);

#ifdef __cplusplus
}
#endif

#endif /* FM1_BSP_DEFINED_H_ */
