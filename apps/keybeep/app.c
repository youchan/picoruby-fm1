/* SPDX-License-Identifier: MPL-2.0 */
/* KEYBEEP (app.h): press a key, hear a sine tone; release, it fades. One voice, last key wins, no velocity.
 * A hardware smoke test for the dev environment (toolchain, build, flashing) before porting PicoRuby onto
 * fm1-base's platform. Part of the unity build (device/unity.c, host/plat_host.c), after the platform:
 * gfx.c is in scope. */
#include "fastmath.h"

static volatile int32_t voice_note = -1;   /* the held key's MIDI note, last one pressed wins; -1 = none held */
static float voice_phase, voice_level;

void app_init(void) {}

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    uint32_t i;
    int32_t note = voice_note;
    float target = note >= 0 ? 0.25f : 0.0f;
    float inc = note >= 0 ? 440.0f * fm_exp2f((float)(note - 69) / 12.0f) / 44100.0f : 0.0f;
    float gain = (float)master_q12 / 4096.0f * 8300000.0f;   /* MASTER, read once a block */
    for (i = 0; i < n; i++) {
        float s;
        voice_level += (target - voice_level) * 0.004f;   /* ~5 ms attack and release: no click */
        voice_phase += inc;
        if (voice_phase >= 1.0f)
            voice_phase -= 1.0f;
        s = fm_sinf(voice_phase * 6.2831853f) * voice_level * gain;
        lr[2 * i] = (int32_t)s;
        lr[2 * i + 1] = (int32_t)s;
    }
}

void app_panic(void)
{
    voice_note = -1;
    voice_level = 0.0f;
}

static uint32_t keys_held;

static void input(void)
{
    uint32_t keys = plat_keys(), k;
    for (k = 0; k < NKEYS; k++) {
        uint32_t bit = 1u << k;
        int32_t note = 53 + (int32_t)k;      /* key 0 = F3 (MIDI 53), as fm1-base's other firmwares count it */
        if ((keys & bit) && !(keys_held & bit))
            voice_note = note;
        else if (!(keys & bit) && (keys_held & bit) && voice_note == note)
            voice_note = -1;
    }
    keys_held = keys;
}

void app_ui_init(void)
{
    lcd_fill(0, 0, 240, 240, C_BLACK);
    cv_begin(240, 60, C_BLACK);
    cv_text(10, 10, &FONT_B, "KEYBEEP", C_WHITE);
    cv_text(10, 36, &FONT_XS, "press a key", C_GRAY);
    cv_blit(0, 90);
}

void app_frame(void)
{
    static int playing = -1;
    input();
    if ((voice_note >= 0) != playing) {
        playing = voice_note >= 0;
        cv_begin(240, 24, C_BLACK);
        cv_text(10, 4, &FONT_XS, playing ? "PLAYING" : "", C_HI);
        cv_blit(0, 150);
    }
}

void app_input_only(void) { input(); }
void app_say(const char *a, const char *b) { (void)a; (void)b; }
