/* SPDX-License-Identifier: MIT */
/* FM1::LCD's drawing, straight to the panel: no framebuffer. Every call clips its rectangle to the
 * screen and the clip rectangle, opens that window on the panel and sends it row by row through
 * felucca-bsp's 480-byte row buffer (fm1_lcd.h's fm1_lcd_row). The panel's own memory keeps the
 * picture, so an app only sends what changed.
 *
 * Included by fm1_bsp.c after fm1_lcd.h, and by tests/ with a fake panel: what it uses from outside
 * is fm1_lcd_init, fm1_lcd_window, fm1_lcd_row, fm1_lcd_row_send, FM1_LCD_WIDTH / HEIGHT, and the
 * Shinonome ASCII fonts (ascii_12, ascii_16: port/femtoruby/build.sh generates them). */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "fm1_bsp.h"
#include "ascii_12_table.h"
#include "ascii_16_table.h"

typedef struct { int32_t x0, y0, x1, y1; } lcd_rect;    /* x1, y1: one past the end */

static lcd_rect lcd_clip = { 0, 0, FM1_LCD_WIDTH, FM1_LCD_HEIGHT };
static bool lcd_ready;

/* x, y, w, h cut to lim; false when nothing is left. 64 bits: x + w can overflow 32 */
static bool lcd_cut(const lcd_rect *lim, int32_t x, int32_t y, int32_t w, int32_t h, lcd_rect *r)
{
    int64_t x1 = (int64_t)x + w, y1 = (int64_t)y + h;
    r->x0 = x > lim->x0 ? x : lim->x0;
    r->y0 = y > lim->y0 ? y : lim->y0;
    r->x1 = x1 < lim->x1 ? (int32_t)x1 : lim->x1;
    r->y1 = y1 < lim->y1 ? (int32_t)y1 : lim->y1;
    return r->x0 < r->x1 && r->y0 < r->y1;
}

static void lcd_put(uint32_t i, uint16_t rgb)           /* the panel takes the high byte first */
{
    fm1_lcd_row[2u * i] = (uint8_t)(rgb >> 8);
    fm1_lcd_row[2u * i + 1u] = (uint8_t)rgb;
}

/* A timeout switched the SPI off (fm1_lcd.h): start the panel over at the next call */
static int lcd_fail(void)
{
    lcd_ready = false;
    return FM1_LCD_ERR_TIMEOUT;
}

static int lcd_solid(const lcd_rect *r, uint16_t rgb)
{
    uint32_t w = (uint32_t)(r->x1 - r->x0);
    if (fm1_lcd_window((uint32_t)r->x0, (uint32_t)r->y0, w, (uint32_t)(r->y1 - r->y0)))
        return lcd_fail();
    for (uint32_t i = 0; i < w; i++)
        lcd_put(i, rgb);
    for (int32_t y = r->y0; y < r->y1; y++)
        if (fm1_lcd_row_send(w))
            return lcd_fail();
    return 0;
}

/* The first call that draws starts the panel (~0.4 s of its reset delays) and clears it: its memory
 * holds noise after power-on */
static int lcd_start(void)
{
    static const lcd_rect all = { 0, 0, FM1_LCD_WIDTH, FM1_LCD_HEIGHT };
    if (lcd_ready)
        return 0;
    if (fm1_lcd_init())
        return FM1_LCD_ERR_TIMEOUT;
    lcd_ready = true;
    return lcd_solid(&all, 0);
}

int FM1_lcd_fill(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t rgb)
{
    lcd_rect r;
    int rc = lcd_start();
    if (rc || !lcd_cut(&lcd_clip, x, y, w, h, &r))
        return rc;
    return lcd_solid(&r, rgb);
}

int FM1_lcd_image(int32_t x, int32_t y, int32_t w, int32_t h, const uint8_t *px, uint32_t len)
{
    lcd_rect r;
    if (w < 0 || h < 0 || (int64_t)w * h > (int64_t)(len / 2u))
        return FM1_LCD_ERR_ARG;
    int rc = lcd_start();
    if (rc || !lcd_cut(&lcd_clip, x, y, w, h, &r))
        return rc;
    uint32_t n = (uint32_t)(r.x1 - r.x0);
    if (fm1_lcd_window((uint32_t)r.x0, (uint32_t)r.y0, n, (uint32_t)(r.y1 - r.y0)))
        return lcd_fail();
    for (int32_t py = r.y0; py < r.y1; py++) {
        const uint8_t *s = px + 2u * ((uint32_t)(py - y) * (uint32_t)w + (uint32_t)(r.x0 - x));
        for (uint32_t i = 0; i < 2u * n; i++)
            fm1_lcd_row[i] = s[i];
        if (fm1_lcd_row_send(n))
            return lcd_fail();
    }
    return 0;
}

/* size is the text's height: a multiple of 16 (the 8x16 font) or of 12 (the 6x12 one), scaled */
static bool lcd_font(int32_t size, const uint8_t **font, int32_t *fw, int32_t *fh, int32_t *scale)
{
    if (size <= 0 || size > (int32_t)FM1_LCD_HEIGHT || (size % 16 && size % 12))
        return false;
    *fh = size % 16 ? 12 : 16;
    *fw = *fh / 2;
    *font = size % 16 ? ascii_12 : ascii_16;
    *scale = size / *fh;
    return true;
}

int FM1_lcd_text(int32_t x, int32_t y, const uint8_t *s, uint32_t len, uint16_t fg, uint16_t bg, int32_t size)
{
    const uint8_t *font;
    int32_t fw, fh, scale;
    lcd_rect r;
    if (len > 0x7FFFu || !lcd_font(size, &font, &fw, &fh, &scale))
        return FM1_LCD_ERR_ARG;
    int rc = lcd_start();
    if (rc || !lcd_cut(&lcd_clip, x, y, (int32_t)len * fw * scale, size, &r))
        return rc;
    uint32_t n = (uint32_t)(r.x1 - r.x0);
    uint32_t glyph = (uint32_t)(fw * fh) / 8u;          /* bytes a character, its rows packed bit by bit */
    /* where the first column to draw falls: character, its font column, the step within that */
    uint32_t skip = (uint32_t)((int64_t)r.x0 - x);
    uint32_t ch0 = skip / (uint32_t)(fw * scale);
    uint32_t col0 = skip % (uint32_t)(fw * scale) / (uint32_t)scale;
    uint32_t sub0 = skip % (uint32_t)scale;
    if (fm1_lcd_window((uint32_t)r.x0, (uint32_t)r.y0, n, (uint32_t)(r.y1 - r.y0)))
        return lcd_fail();
    int32_t drawn = -1;                                 /* the font row in the row buffer */
    for (int32_t py = r.y0; py < r.y1; py++) {
        int32_t row = (int32_t)(((int64_t)py - y) / scale);
        if (row != drawn) {
            uint32_t ch = ch0, col = col0, sub = sub0;
            for (uint32_t i = 0; i < n; i++) {
                uint8_t c = s[ch] >= 0x20u && s[ch] <= 0x7Eu ? s[ch] : '?';
                uint32_t bit = (uint32_t)(row * fw) + col;
                const uint8_t *g = font + (c - 0x20u) * glyph;
                lcd_put(i, g[bit / 8u] & (0x80u >> (bit % 8u)) ? fg : bg);
                if (++sub == (uint32_t)scale) {
                    sub = 0;
                    if (++col == (uint32_t)fw) {
                        col = 0;
                        ch++;
                    }
                }
            }
            drawn = row;
        }
        if (fm1_lcd_row_send(n))
            return lcd_fail();
    }
    return 0;
}

static uint32_t lcd_clip_pack(void)                     /* each edge is 0..240: a byte */
{
    return (uint32_t)lcd_clip.x0 | (uint32_t)lcd_clip.y0 << 8 |
           (uint32_t)lcd_clip.x1 << 16 | (uint32_t)lcd_clip.y1 << 24;
}

uint32_t FM1_lcd_clip(int32_t x, int32_t y, int32_t w, int32_t h)
{
    uint32_t old = lcd_clip_pack();
    lcd_rect r;
    if (lcd_cut(&lcd_clip, x, y, w, h, &r))
        lcd_clip = r;
    else
        lcd_clip.x1 = lcd_clip.x0;                      /* nothing in common: draw nothing */
    return old;
}

void FM1_lcd_clip_restore(uint32_t old)
{
    lcd_clip.x0 = (int32_t)(old & 0xFFu);
    lcd_clip.y0 = (int32_t)(old >> 8 & 0xFFu);
    lcd_clip.x1 = (int32_t)(old >> 16 & 0xFFu);
    lcd_clip.y1 = (int32_t)(old >> 24);
}
