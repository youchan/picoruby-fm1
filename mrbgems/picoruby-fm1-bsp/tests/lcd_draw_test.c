/* SPDX-License-Identifier: MIT */
/* ports/fm1/lcd_draw.h against a fake panel: each call's pixels compared with a picture drawn the
 * plain way, and no pixel sent outside the clipped rectangle. Run it with run.sh. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FM1_LCD_WIDTH 240u
#define FM1_LCD_HEIGHT 240u
static uint8_t fm1_lcd_row[FM1_LCD_WIDTH * 2u];
static uint16_t panel[240][240], want[240][240];
static uint32_t wx, wy, ww, wh, rows, sent, inits;
static int fail_in = -1;                        /* fail the nth transfer from now */

static int failing(void) { return fail_in >= 0 && fail_in-- == 0; }
static int fm1_lcd_init(void) { inits++; memset(panel, 0x5A, sizeof panel); return failing() ? -1 : 0; }
static int fm1_lcd_window(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    assert(rows == wh);                         /* the last window was filled completely */
    assert(w && h && x + w <= 240 && y + h <= 240);
    wx = x; wy = y; ww = w; wh = h; rows = 0;
    return failing() ? (rows = wh, -1) : 0;
}
static int fm1_lcd_row_send(uint32_t w)
{
    assert(w == ww && rows < wh);
    for (uint32_t i = 0; i < w; i++)
        panel[wy + rows][wx + i] = (uint16_t)(fm1_lcd_row[2 * i] << 8 | fm1_lcd_row[2 * i + 1]);
    rows++;
    sent += w;
    return failing() ? (rows = wh, -1) : 0;
}
#include "lcd_draw.h"

static int cx0, cy0, cx1 = 240, cy1 = 240;      /* the clip, as the plain drawing sees it */
static void dot(int x, int y, uint16_t c)
{
    if (x >= cx0 && x < cx1 && y >= cy0 && y < cy1)
        want[y][x] = c;
}
static void same(void) { assert(!memcmp(panel, want, sizeof panel)); }
static int rnd(int lo, int hi) { return lo + rand() % (hi - lo + 1); }

int main(void)
{
    static uint8_t img[64 * 64 * 2];
    static const int SIZES[] = { 12, 16, 24, 32, 36, 48, 64, 240 };
    for (unsigned i = 0; i < sizeof img; i++)
        img[i] = (uint8_t)rand();

    assert(FM1_lcd_fill(0, 0, 0, 0, 1) == 0 && inits == 1);     /* starts and clears the panel */
    same();

    for (int n = 0; n < 3000; n++) {
        int x = rnd(-80, 250), y = rnd(-80, 250), w = rnd(-2, 64), h = rnd(-2, 64);
        uint16_t fg = (uint16_t)rand(), bg = (uint16_t)rand();
        uint32_t old = 0;
        int clipped = n % 3 == 0;
        if (clipped) {
            int a = rnd(-20, 230), b = rnd(-20, 230), c = rnd(0, 120), d = rnd(0, 120);
            old = FM1_lcd_clip(a, b, c, d);
            cx0 = a > 0 ? a : 0; cy0 = b > 0 ? b : 0;
            cx1 = a + c < 240 ? a + c : 240; cy1 = b + d < 240 ? b + d : 240;
        }
        switch (n % 4) {
        case 0:
            assert(FM1_lcd_fill(x, y, w, h, fg) == 0);
            for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) dot(x + i, y + j, fg);
            break;
        case 1:
            if (w < 0 || h < 0) { assert(FM1_lcd_image(x, y, w, h, img, sizeof img) == FM1_LCD_ERR_ARG); break; }
            assert(FM1_lcd_image(x, y, w, h, img, sizeof img) == 0);
            for (int j = 0; j < h; j++) for (int i = 0; i < w; i++)
                dot(x + i, y + j, (uint16_t)(img[2 * (j * w + i)] << 8 | img[2 * (j * w + i) + 1]));
            break;
        default: {
            uint8_t s[12];
            int len = rnd(0, 12), size = SIZES[rnd(0, 7)];
            int fh = size % 16 ? 12 : 16, fw = fh / 2, k = size / fh;
            const uint8_t *font = fh == 12 ? ascii_12 : ascii_16;
            for (int i = 0; i < len; i++) s[i] = (uint8_t)rand();
            assert(FM1_lcd_text(x, y, s, (uint32_t)len, fg, bg, size) == 0);
            for (int i = 0; i < len; i++) {
                int c = s[i] < 0x20 || s[i] > 0x7E ? '?' : s[i];
                for (int j = 0; j < size; j++) for (int l = 0; l < fw * k; l++) {
                    int bit = (j / k) * fw + l / k;
                    int on = font[(c - 32) * fw * fh / 8 + bit / 8] >> (7 - bit % 8) & 1;
                    dot(x + i * fw * k + l, y + j, on ? fg : bg);
                }
            }
        } }
        if (clipped) { FM1_lcd_clip_restore(old); cx0 = cy0 = 0; cx1 = cy1 = 240; }
        same();
    }

    /* far coordinates don't wrap around */
    sent = 0;
    assert(!FM1_lcd_fill(2147483647, 0, 2147483647, 5, 1) && !FM1_lcd_fill(-2147483647 - 1, 0, 100, 5, 1));
    assert(!FM1_lcd_text(-2147483647 - 1, 0, (const uint8_t *)"abc", 3, 1, 0, 16) && sent == 0);
    /* nested clips narrow and come back; disjoint ones draw nothing */
    uint32_t a = FM1_lcd_clip(10, 10, 20, 20), b = FM1_lcd_clip(25, 25, 50, 50);
    FM1_lcd_fill(0, 0, 240, 240, 7); assert(sent == 25); sent = 0;
    uint32_t c = FM1_lcd_clip(200, 200, 9, 9);
    FM1_lcd_fill(0, 0, 240, 240, 7); assert(sent == 0);
    FM1_lcd_clip_restore(c); FM1_lcd_clip_restore(b); FM1_lcd_clip_restore(a);
    FM1_lcd_fill(0, 0, 240, 240, 7); assert(sent == 240 * 240);
    /* bad arguments send nothing */
    sent = 0;
    assert(FM1_lcd_text(0, 0, (const uint8_t *)"a", 1, 1, 0, 20) == FM1_LCD_ERR_ARG);
    assert(FM1_lcd_image(0, 0, 65, 64, img, sizeof img) == FM1_LCD_ERR_ARG && sent == 0);
    /* a timeout is reported, and the next call starts the panel over */
    assert(inits == 1);
    fail_in = 3;
    assert(FM1_lcd_fill(0, 0, 10, 10, 1) == FM1_LCD_ERR_TIMEOUT);
    assert(FM1_lcd_fill(0, 0, 1, 1, 9) == 0 && inits == 2 && panel[0][0] == 9 && panel[239][239] == 0);
    puts("lcd_draw: ok");
    return 0;
}
