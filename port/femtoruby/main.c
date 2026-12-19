/* SPDX-License-Identifier: MIT */
/* R2P2/FemtoRuby's entry point for the bare M-VAVE FM-1 (felucca-bsp, no fm1-base). Chip bring-up
 * (crt0.S -> fm1_cstart -> here) mirrors felucca-bsp's examples/hwtest exactly, minus the screen,
 * key matrix and ADC (no display wired up): clock/guards are already set up by the time app_main()
 * runs. picorb_hal_* (picoruby-machine/include/hal.h's contract) is implemented here against
 * felucca-bsp's raw USB CDC ring buffers (chip/usb.c's cdc_in/cdc_out), the same way
 * picoruby-machine/ports/rp2040/machine.c does it against TinyUSB -- read that file first if this
 * one needs changing, it is the reference this was adapted from. */
#define FELUCCA_CDC 1
#define FELUCCA_OTA 1                   /* the update entry (chip/ota.c): fm1_install.py and the web installers can
                                         * replace this firmware over USB-MIDI, as with any felucca-bsp firmware */
#ifndef FELUCCA_ID
#define FELUCCA_ID "FM-1_9900"          /* the identity the installers see: a made-up one, unused elsewhere. It must
                                         * equal the package's (scripts/make-fwsc.py reads it from here): an install
                                         * checks that the FM-1 reports it after the restart */
#endif
/* the flash (fm1_flash.h): the app area is the package's bigger slot, [0x4000, 0xE0000) (scripts/make-fwsc.py), and
 * the only region this firmware writes is the update's staging area, [0xE0000, 0xE5000) (ota.c OTA_AREA): the
 * driver refuses any other write */
#define FL_APP_END 0x000E0000u
#define FM1_FLASH_WRITE_REGIONS(X) X(0x000E0000u, 0x000E5000u)
/* felucca-bsp's chip headers assume no C library (their own chip/libc.c supplies memset/memcpy/
 * memcmp). We need a real one for picoruby, so we link the toolchain's newlib (-lc -lm) instead
 * of including chip/libc.c: the two define the same symbols and would conflict. */
#define RING_PUBLISH() __asm__ volatile("" ::: "memory")   /* chip/usb.c's memory barrier between
                                                             * producing a ring entry and publishing it */
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#include "fm1_time.h"
#include "fm1_sys.h"
#include "fm1_irq.h"
#include "fm1_guard.h"
#include "fm1_timer.h"
#include "fm1_gpio.h"
#include "fm1_flash.h"                   /* the update's staging writes (ota_erase/ota_prog below) */
/* textual include, as felucca-bsp's own examples do: our hal.c below reaches
 * cdc_in, cdc_out, ci_r, ci_w, co_r, co_w and cdc.dtr directly, which only works in the same
 * translation unit. */
#include "usb.c"

#include <time.h>
#include <sys/stat.h>
#include <sys/time.h>                    /* gettimeofday (newlib stub, next to Machine_get_hwclock) */
#include "estalloc_mrubyc.h"             /* PICORB_ESTALLOC_MRUBYC_INIT: must run before mrbc_init() */
#include "hal.h"                         /* picoruby-machine: picorb_hal_* -> mrbc_hal_* (PICORB_VM_MRUBYC) */
#include "machine.h"                     /* picoruby-machine: Machine_*, machine_sleep_result_t */
#include "ringbuffer.h"                  /* picoruby-machine: RingBuffer_* (platform-independent) */
#include "io-console.h"                  /* picoruby-io-console: io_raw_q(), io_echo_q() */
#include "watchdog.h"                    /* picoruby-watchdog: Watchdog_* */
#include "gpio.h"                        /* picoruby-gpio: GPIO_* */
#include "irq.h"                         /* picoruby-irq: IRQ_*, IRQ_hal_atomic_* */
#include "picorb_random.h"               /* picoruby-random: picorb_random_bytes */
#include "picoruby.h"                    /* mrbc_init, mrbc_create_task, mrbc_run, picoruby_init_require */

extern uint32_t _data_start[], _data_end[], _data_load[], _bss_start[], _bss_end[];
extern uint32_t _rt_start[], _rt_end[], _rt_load[];

/* felucca-bsp's own two-bad-boots-in-a-row -> UBOOT guard (examples/hwtest/hwtest.c) */
static volatile struct { uint32_t magic, pending, failed; } guard __attribute__((section(".noinit")));

/* fm1_alnk0_irq (audio) is picoruby-fm1-bsp's: mrbgems/picoruby-fm1-bsp/ports/fm1/fm1_bsp.c */
void fm1_spi1_irq(void) {}               /* isr_spi1 is linked but no SD read-ahead runs */

static void fm1_fault(const fm1_crash_t *c)   /* fm1_irq.h's fault path: no crash screen yet, just say so and reset */
{
    const char msg[] = "\r\n[FM-1] CPU fault, resetting\r\n";
    picorb_hal_write(1, msg, sizeof msg - 1);
    (void)c;
    fm1_reboot();
}

static volatile uint32_t ms;

/* ------------------------------------------------------------------------------- the update --- */
/* chip/ota.c: the installer's M-UPGRADE session over USB-MIDI (fm1_install.py, the web installers). It answers their
 * handshake with FELUCCA_ID, pulls the package's update loader into the staging area, and on the installer's
 * "success" writes the update record and resets: the SPL then runs that loader, which writes the package. Nothing
 * is committed before that; a failure erases the staging area and this firmware carries on. The hooks below are
 * felucca-bsp's examples/hwtest's; usb_service (below) drives it from the scheduler. */
#include "ota.c"
static uint8_t flash_ok;                 /* the expected 1 MiB flash part: only then may the update write it */
void FM1_audio_stop(void) __attribute__((weak));   /* picoruby-fm1-bsp (FM1::Audio), when linked */
static uint32_t ota_now_ms(void) { return ms; }
static void ota_idle(void) { fm1_wdt_feed(); }
static int ota_in_area(uint32_t off, uint32_t n) { return FL_IN(off, n, OTA_AREA, OTA_AREA + OTA_AREA_LEN); }
static int ota_erase(uint32_t off)
{
    uint32_t took;
    if (!ota_in_area(off, 0x1000u) || (off & 0xFFFu))
        return -8;
    return fl_erase4k(off, &took);       /* ~17 ms with interrupts off (the audio is stopped: usb_service) */
}
static int ota_prog(uint32_t off, const void *p, uint32_t n)
{
    if (!ota_in_area(off, n))
        return -8;
    return fl_write(off, p, n);
}
static int ota_fread(uint32_t off, void *p, uint32_t n) { return fl_read(off, p, n); }
static void ota_show(uint32_t step, int32_t code)   /* no screen: the steps on the console */
{
    static const char *const STEP[] = {"", "package", "check head", "loader", "confirm", "restart"};
    char b[48];
    int n;
    if (step < 9u)
        n = snprintf(b, sizeof b, "\r\n[update] %s\r\n", STEP[step < 6u ? step : 0]);
    else
        n = snprintf(b, sizeof b, "\r\n[update] %s (%ld)\r\n", code == 1 ? "dry run ok" : "failed", (long)code);
    picorb_hal_write(1, b, n);
}
static void ota_commit(const uint8_t *parm)
{
    guard.pending = 0;                   /* an intentional reset, not a failed boot */
    guard.failed = 0;
    usb_detach();
    fm1_delay_ms(30);
    fm1_enter_update(parm);              /* the record into RAM, core reset (fm1_sys.h): the SPL runs the loader */
}

/* ---------------------------------------------------------------- stdin ring + line editing --- */
/* Ported from picoruby-machine/ports/rp2040/machine.c (same buffer sizes, same canonical-mode
 * state machine): backspace/DEL editing, CR/LF ends a line, Ctrl-D is EOF, Ctrl-C/Ctrl-Z raise a
 * signal instead of being buffered. Raw mode (io_raw_q()) passes every byte straight through. */
#ifndef PICORB_STDIN_BUFFER_SIZE
#define PICORB_STDIN_BUFFER_SIZE 512u
#endif
static uint8_t stdin_buf_mem[sizeof(RingBuffer) + PICORB_STDIN_BUFFER_SIZE] __attribute__((aligned(4)));
static RingBuffer *stdin_rb = (RingBuffer *)stdin_buf_mem;

volatile int sigint_status = 0;          /* MACHINE_SIG_NONE; picoruby-machine's machine.h names these */
#define SIG_NONE 0
#define SIG_INT  1
#define SIG_TSTP 2

bool picorb_hal_stdin_push(uint8_t ch)
{
    if (!io_raw_q()) {
        if (ch == 3) { sigint_status = SIG_INT; return true; }
        if (ch == 26) { sigint_status = SIG_TSTP; return true; }
    }
    return RingBuffer_push(stdin_rb, ch);
}

#ifndef PICORB_CANONICAL_BUF_SIZE
#define PICORB_CANONICAL_BUF_SIZE 128u
#endif
static uint8_t canon_buf[PICORB_CANONICAL_BUF_SIZE];
static int canon_len, canon_read_pos;
static bool canon_eof;
enum { CANON_ACCUMULATING = 0, CANON_LINE_READY = 1, CANON_EOF = 2 };

static int canon_process_char(uint8_t raw)
{
    if (raw == 8 || raw == 127) {
        if (canon_len > 0) {
            canon_len--;
            if (io_echo_q())
                picorb_hal_write(1, "\b \b", 3);
        }
        return CANON_ACCUMULATING;
    }
    if (raw == '\n' || raw == '\r') {
        if (canon_len < (int)PICORB_CANONICAL_BUF_SIZE)
            canon_buf[canon_len++] = raw;
        if (io_echo_q())
            picorb_hal_write(1, "\r\n", 2);
        canon_read_pos = 0;
        return CANON_LINE_READY;
    }
    if (raw == 4) {                      /* Ctrl-D */
        if (canon_len == 0) {
            canon_eof = true;
            return CANON_EOF;
        }
        canon_read_pos = 0;
        return CANON_LINE_READY;
    }
    if (raw == 27)                       /* ESC: ignore (no arrow-key/escape sequences yet) */
        return CANON_ACCUMULATING;
    if (canon_len < (int)PICORB_CANONICAL_BUF_SIZE) {
        canon_buf[canon_len++] = raw;
        if (io_echo_q())
            picorb_hal_write(1, &raw, 1);
    }
    return CANON_ACCUMULATING;
}

/* --------------------------------------------------------------------- IO::Console (io-console) --- */
/* picoruby-io-console declares io_raw_q()/io_echo_q() in its header but implements them per
 * platform under ports/<name>/ (picoruby-mruby/.../ports/rp2040, .../posix, ...); we never
 * registered an fm1 port (build_config/fm1-femtoruby.rb has no conf.ports call), so nothing
 * provided them and the link failed. Copied verbatim from ports/rp2040/io-console.c: plain state
 * flags, nothing platform-specific about it. */
static bool raw_mode, raw_mode_saved;
static bool echo_mode = true, echo_mode_saved = true;
bool io_raw_q(void) { return raw_mode; }
void io_raw_bang(bool nonblock) { (void)nonblock; raw_mode_saved = raw_mode; raw_mode = true; }
void io_cooked_bang(void) { raw_mode_saved = raw_mode; raw_mode = false; }
void io_echo_eq(bool flag) { echo_mode_saved = echo_mode; echo_mode = flag; }
bool io_echo_q(void) { return echo_mode; }
void io__restore_termios(void) { raw_mode = raw_mode_saved; echo_mode = echo_mode_saved; }

/* ------------------------------------------------------------------------- require (platform) --- */
void Platform_name(char *buf, size_t size)   /* another per-port function (ports/rp2040/platform.c) */
{
    strncpy(buf, "fm1", size);
    buf[size - 1] = '\0';
}

/* ------------------------------------------------------------------------------------ Machine --- */
/* picoruby-machine/include/machine.h's own port contract (ports/rp2040/machine.c is the reference):
 * sleep/bootsel/unique-id/hwclock are stubbed for now (no low-power modes, no RTC, no board id
 * wired up yet on felucca-bsp) rather than left unimplemented, so Ruby gets a clean "not supported"
 * instead of a build that fails to link. */
machine_sleep_result_t Machine_sleep_timer(bool deep, uint32_t ms) { (void)deep; (void)ms; return MACHINE_SLEEP_ESTATE; }
machine_sleep_result_t Machine_sleep_gpio(bool deep, int pin, bool edge, bool high)
{ (void)deep; (void)pin; (void)edge; (void)high; return MACHINE_SLEEP_ESTATE; }
void Machine_delay_ms(uint32_t dur) { uint32_t t0 = ms; while ((uint32_t)(ms - t0) < dur) ; }
void Machine_busy_wait_ms(uint32_t dur) { Machine_delay_ms(dur); }
void Machine_busy_wait_us(uint32_t us)
{
    uint32_t t0 = fm1_ticks();
    while ((uint32_t)(fm1_ticks() - t0) < us * FM1_TICKS_PER_US)
        ;
}
bool Machine_get_unique_id(char *id_str) { (void)id_str; return false; }
bool Machine_tud_mounted_q(void) { return usb.config != 0; }
uint32_t Machine_stack_usage(void) { return 0; }
/* No battery-backed RTC on this chip, but a bare "not supported" (false) isn't safe here: R2P2's
 * own main_task.rb calls Machine.set_hwclock(0) unguarded (not in its begin/rescue), and
 * picoruby-machine's mrubyc binding (src/mrubyc/machine.c) raises RuntimeError on a false return
 * -- an uncaught exception that kills the whole task before it ever reaches the real shell
 * startup below it. A software clock (an offset from this file's own uptime counter, ms) is
 * honest about what's actually available and happens to make the unguarded call succeed too. */
static int64_t hwclock_offset_s;   /* wall-clock seconds at ms == 0 */
bool Machine_set_hwclock(const struct timespec *ts)
{
    hwclock_offset_s = (int64_t)ts->tv_sec - (int64_t)(ms / 1000u);
    return true;
}
bool Machine_get_hwclock(struct timespec *ts)
{
    ts->tv_sec = (time_t)(hwclock_offset_s + (int64_t)(ms / 1000u));
    ts->tv_nsec = (long)(ms % 1000u) * 1000000L;
    return true;
}
/* newlib's time()/Time.now land here via _gettimeofday_r -> gettimeofday (the plain name: see the
 * "newlib stubs" section below for why, and what happens without it): the same software clock. */
int gettimeofday(struct timeval *__restrict tv, void *__restrict tz)
{
    (void)tz;
    struct timespec ts;
    Machine_get_hwclock(&ts);
    tv->tv_sec = ts.tv_sec;
    tv->tv_usec = (suseconds_t)(ts.tv_nsec / 1000L);
    return 0;
}
void Machine_exit(int status) { (void)status; }
void Machine_reboot(void) { fm1_reboot(); }
uint64_t Machine_uptime_us(void) { return (uint64_t)ms * 1000u; }
void Machine_uptime_formatted(char *buf, int maxlen) { snprintf(buf, (size_t)maxlen, "%lums", (unsigned long)ms); }
bool Machine_bootsel_pressed_q(void) { return false; }
void Machine_tud_task(void) {}           /* usb_poll() already runs every timer5 tick */

/* ------------------------------------------------------------------------------- Watchdog --- */
/* picoruby-r2p2's main_task.rb calls Watchdog.disable unconditionally before anything else, so
 * this has to link even though nothing (yet) re-enables it from Ruby. felucca-bsp's own
 * reset-mode watchdog (fm1_sys.h) only takes an encoded timeout -- 0xA (1 s) .. 0xF (32 s),
 * doubling each step, not a millisecond count -- so Watchdog.enable's delay_ms is rounded up to
 * the smallest step that covers it, clamped to that range. fm1_cstart (below) already arms it
 * with 0x0D (~8 s) before app_main runs, as felucca-bsp's own two-bad-boots guard; Ruby code
 * calling Watchdog.enable/disable only takes over from there. */
void Watchdog_enable(uint32_t delay_ms, bool pause_on_debug)
{
    (void)pause_on_debug;                /* no debug-halt-aware watchdog gating on this chip */
    uint32_t span_ms = 1000u;
    uint8_t t = 0x0A;
    while (span_ms < delay_ms && t < 0x0F) {
        span_ms <<= 1;
        t++;
    }
    fm1_wdt_arm(t);
}
void Watchdog_disable(void) { fm1_wdt_stop(); }
void Watchdog_reboot(uint32_t delay_ms) { Watchdog_enable(delay_ms, false); }  /* armed, never fed again */
void Watchdog_start_tick(uint32_t cycles) { (void)cycles; }  /* fm1_wdt_arm starts its own tick source */
void Watchdog_update(void) { fm1_wdt_feed(); }
bool Watchdog_caused_reboot(void) { return (fm1_boot.p3_rst & 0x04u) != 0; }  /* bit2: WDT (fm1_sys.h) */
bool Watchdog_enable_caused_reboot(void)
{
    /* This chip has no scratch-register tagging to tell "Watchdog.enable's own timeout" apart
     * from any other watchdog reset path (e.g. Watchdog.reboot) the way RP2040's SDK does. */
    return Watchdog_caused_reboot();
}
uint32_t Watchdog_get_count(void) { return 0; }  /* no readable countdown register on this chip */

/* ----------------------------------------------------------------------------------- GPIO --- */
/* picoruby-shell requires 'gpio' in the same begin/rescue block as 'littlefs'/'vfs' (shell.rb):
 * if gpio fails to load, littlefs/vfs are silently skipped too, falling back to plain `Dir`
 * instead of a flash-backed root volume -- so this has to link even before any script actually
 * drives a pin. felucca-bsp's GPIO registers (fm1_gpio.h) are raw port/bit, with no pin-numbering
 * scheme of its own (real callers go through higher-level drivers, e.g. fm1_input.h): pin here is
 * port*32 + bit, ports PA=0, PB=1, PC=2, PH=7 (fm1_gpio.h's own FM1_PA/PB/PC/PH), matching the
 * one 0x40-byte-stride register block per port fm1-emu's own GPIO model documents identically
 * (fm1-soc/src/lib.rs's memory map comment). GPIO_set_function/open_drain have no corresponding
 * register in fm1_gpio.h (HD0/HD's actual meaning isn't documented anywhere this port can see) --
 * left as clean no-ops rather than guessed at, same as this file's other not-yet-supported Machine
 * stubs. */
static inline uint8_t fm1_gpio_port(uint8_t pin) { return pin >> 5; }
static inline uint32_t fm1_gpio_bit(uint8_t pin) { return 1u << (pin & 0x1Fu); }

int GPIO_pin_num_from_char(const uint8_t *str) { (void)str; return -1; }  /* no named-pin table yet */

void GPIO_init(uint8_t pin)
{
    uint8_t p = fm1_gpio_port(pin);
    uint32_t bit = fm1_gpio_bit(pin);
    FM1_PR(p, FM1_DIR) &= ~bit;           /* default: input */
    FM1_PR(p, FM1_DIE) |= bit;            /* enable the digital input buffer so it can be read */
    FM1_PR(p, FM1_PU) &= ~bit;
    FM1_PR(p, FM1_PD) &= ~bit;
}

void GPIO_set_dir(uint8_t pin, uint8_t dir)
{
    uint8_t p = fm1_gpio_port(pin);
    uint32_t bit = fm1_gpio_bit(pin);
    switch (dir) {
        case IN: FM1_PR(p, FM1_DIR) &= ~bit; FM1_PR(p, FM1_DIE) |= bit; break;
        case OUT: FM1_PR(p, FM1_DIR) |= bit; break;
        case HIGH_Z: break;                /* not supported on this chip */
    }
}

void GPIO_open_drain(uint8_t pin) { (void)pin; }        /* not supported: no register for it */
void GPIO_pull_up(uint8_t pin)
{
    uint8_t p = fm1_gpio_port(pin);
    uint32_t bit = fm1_gpio_bit(pin);
    FM1_PR(p, FM1_PU) |= bit;
    FM1_PR(p, FM1_PD) &= ~bit;
}
void GPIO_pull_down(uint8_t pin)
{
    uint8_t p = fm1_gpio_port(pin);
    uint32_t bit = fm1_gpio_bit(pin);
    FM1_PR(p, FM1_PD) |= bit;
    FM1_PR(p, FM1_PU) &= ~bit;
}
int GPIO_read(uint8_t pin) { return (FM1_PR(fm1_gpio_port(pin), FM1_IN) & fm1_gpio_bit(pin)) != 0; }
void GPIO_write(uint8_t pin, uint8_t val)
{
    uint8_t p = fm1_gpio_port(pin);
    uint32_t bit = fm1_gpio_bit(pin);
    if (val) FM1_PR(p, FM1_OUT) |= bit; else FM1_PR(p, FM1_OUT) &= ~bit;
}
void GPIO_set_function(uint8_t pin, uint8_t function) { (void)pin; (void)function; }  /* not supported */

/* ------------------------------------------------------------------------------------ IRQ --- */
/* The 4 atomic primitives are the only part of picoruby-irq's ISR-to-task event bridge every
 * port must provide (irq.h); this chip's CPU1 is held (fm1_cpu1_stop, used elsewhere in this
 * file) and nothing here runs SMP, so plain __atomic builtins are exactly as correct as on a
 * real single-core target, same as picoruby-irq's own posix port. GPIO-triggered IRQs
 * (IRQ_register_gpio and friends) aren't wired to real pin-change interrupts yet -- nothing in
 * this port's boot path calls IRQ.bind -- so those four stay honest, explicit no-ops rather than
 * guessed-at, same posix-port pattern. */
uint32_t IRQ_hal_atomic_load_u32(const volatile uint32_t *p) { return __atomic_load_n(p, __ATOMIC_SEQ_CST); }
uint32_t IRQ_hal_atomic_or_u32(volatile uint32_t *p, uint32_t bits) { return __atomic_fetch_or(p, bits, __ATOMIC_SEQ_CST); }
uint32_t IRQ_hal_atomic_and_u32(volatile uint32_t *p, uint32_t mask) { return __atomic_fetch_and(p, mask, __ATOMIC_SEQ_CST); }
uint32_t IRQ_hal_atomic_exchange_u32(volatile uint32_t *p, uint32_t v) { return __atomic_exchange_n(p, v, __ATOMIC_SEQ_CST); }
int IRQ_register_gpio(int pin, int event_type, uint32_t debounce_ms) { (void)pin; (void)event_type; (void)debounce_ms; return -1; }
bool IRQ_unregister_gpio(int irq_id) { (void)irq_id; return false; }
bool IRQ_peek_event(int *irq_id, int *event_type) { (void)irq_id; (void)event_type; return false; }
void IRQ_init(void) {}

/* --------------------------------------------------------------------------------- Random --- */
/* JL_RAND (HW register fact, independently confirmed by both felucca-bsp's fm1_ble.h -- "the
 * random-number source", HW doc section 1 -- and fm1-emu's own emulation of it, fm1-soc/src/
 * lib.rs: "a new number at every read"): two 32-bit halves of what reads as a fresh value on
 * every access. Read directly rather than through fm1_ble.h, which pulls in the whole (and, by
 * its own comment, never-run-on-real-hardware) BLE baseband bring-up for a single register pair
 * that has nothing to do with BLE. */
#define FM1_RNG_LO (*(volatile uint32_t *)0x13B00u)
#define FM1_RNG_HI (*(volatile uint32_t *)0x13B04u)
int picorb_random_bytes(void *buf, size_t len)
{
    uint8_t *p = (uint8_t *)buf;
    size_t i = 0;
    while (i < len) {
        uint32_t lo = FM1_RNG_LO, hi = FM1_RNG_HI;
        for (int b = 0; b < 4 && i < len; b++, i++)
            p[i] = (uint8_t)(lo >> (8 * b));
        if (i < len)
            for (int b = 0; b < 4 && i < len; b++, i++)
                p[i] = (uint8_t)(hi >> (8 * b));
    }
    return 0;
}

/* ---------------------------------------------------------------------------------------- ENV --- */
/* picoruby-env's port contract (include/env.h): no persistent environment variables and no RTC
 * yet, so these are all no-ops/UTC. */
void ENV_get_key_value(char **key, size_t *key_len, char **value, size_t *value_len)
{ *key = NULL; *key_len = 0; *value = NULL; *value_len = 0; }
int ENV_unsetenv(const char *name) { (void)name; return 0; }
int ENV_setenv(const char *name, const char *value, int override) { (void)name; (void)value; (void)override; return 0; }
long ENV_get_timezone_offset(void) { return 0; }

/* ------------------------------------------------------------------------------------ littlefs --- */
/* picoruby-require pulls in picoruby-littlefs/vfs transitively (require needs somewhere to look for
 * files), so this is needed just to link, not because this prototype's boot.rb touches a
 * filesystem. Adapted from littlefs's own ports/posix/flash_hal.c (a RAM-backed block device, "the
 * volume lives in a malloc'd buffer"): same idea, but a small static array (no malloc -- untested
 * in this freestanding setup) sized to fit the 96 KB RAM budget rather than posix's 512 KB. Never
 * mounted by anything yet, so its correctness is unverified; swap in real flash sectors
 * (fm1_flash.h) once something actually calls Dir/File. */
#include "lfs.h"
#define LFS_RAM_BLOCK_SIZE 1024u
#define LFS_RAM_BLOCK_COUNT 128u          /* 128 KB total: the real R2P2 shell does mount this now
                                           * (Shell.setup_root_volume), then writes its directory
                                           * tree (two metadata blocks per directory) and 35
                                           * /bin executables (~34 KB of bytecode, at least a
                                           * block each) -- 8 KB ended main_task before the
                                           * prompt, 64 KB still failed writing /etc/init.d/r2p2
                                           * ("No space left on device"). Volatile either way:
                                           * real flash sectors (fm1_flash.h) are the real fix. */
#define LFS_RAM_PAGE_SIZE 256u
static uint8_t lfs_ram_storage[LFS_RAM_BLOCK_SIZE * LFS_RAM_BLOCK_COUNT];

static int lfs_ram_read(const struct lfs_config *c, lfs_block_t block, lfs_off_t off, void *buffer, lfs_size_t size)
{
    memcpy(buffer, lfs_ram_storage + (size_t)block * c->block_size + off, size);
    return LFS_ERR_OK;
}
static int lfs_ram_prog(const struct lfs_config *c, lfs_block_t block, lfs_off_t off, const void *buffer, lfs_size_t size)
{
    uint8_t *dst = lfs_ram_storage + (size_t)block * c->block_size + off;
    const uint8_t *src = (const uint8_t *)buffer;
    for (lfs_size_t i = 0; i < size; i++)
        dst[i] &= src[i];                 /* NOR flash can only clear bits */
    return LFS_ERR_OK;
}
static int lfs_ram_erase(const struct lfs_config *c, lfs_block_t block)
{
    memset(lfs_ram_storage + (size_t)block * c->block_size, 0xff, c->block_size);
    return LFS_ERR_OK;
}
static int lfs_ram_sync(const struct lfs_config *c) { (void)c; return LFS_ERR_OK; }

void littlefs_hal_init_config(struct lfs_config *cfg)
{
    memset(cfg, 0, sizeof(struct lfs_config));
    cfg->read = lfs_ram_read;
    cfg->prog = lfs_ram_prog;
    cfg->erase = lfs_ram_erase;
    cfg->sync = lfs_ram_sync;
    cfg->read_size = LFS_RAM_PAGE_SIZE;
    cfg->prog_size = LFS_RAM_PAGE_SIZE;
    cfg->block_size = LFS_RAM_BLOCK_SIZE;
    cfg->block_count = LFS_RAM_BLOCK_COUNT;
    cfg->block_cycles = 500;
    cfg->cache_size = LFS_RAM_PAGE_SIZE;
    cfg->lookahead_size = 16;
}
void littlefs_hal_erase_all(void) { memset(lfs_ram_storage, 0xff, sizeof lfs_ram_storage); }

/* ------------------------------------------------------------------------------- newlib stubs --- */
/* The freestanding-newlib syscall stub set (no real OS underneath): nothing here is on the hot
 * path -- the VM's own allocator (Estalloc, over heap_pool below) never calls malloc, so sbrk
 * failing closed is deliberate, not a placeholder to come back to.
 *
 * Names matter here: JieLi's newlib (libg.a) is built so that the reentrant wrappers call the
 * *plain* names -- _fstat_r -> fstat, _write_r -> write, _read_r -> read, _close_r -> close,
 * _lseek_r -> lseek, _sbrk_r -> sbrk, _kill_r -> kill, _getpid_r -> getpid (and
 * _gettimeofday_r -> gettimeofday, defined next to Machine_get_hwclock above) -- and libg.a's own fallback definitions of those plain
 * names (sysfstat.o, syswrite.o, ...) just call the _r wrapper straight back. With only the
 * usual underscore names defined here (_fstat etc., which nothing references, so --gc-sections
 * dropped them), the first stdio call -- littlefs's LFS_ERROR printf on an unformatted volume,
 * via __smakebuf_r -> _fstat_r -- recursed fstat <-> _fstat_r forever: the stack ran down
 * through all of RAM into MMIO, a pushed return address set 0x10008 bit 3 and released core 1
 * from garbage, and core 1's immediate fault reset the chip ~1.2 s into every boot. Defining the
 * plain names here keeps libg.a's recursive fallbacks from ever being linked. isatty is the one
 * exception: libg.a's isatty calls _isatty, so that one keeps its underscore. */
void _exit(int status)                  /* newlib's abort() -> _exit(); nothing to return to here */
{
    (void)status;
    fm1_irq_off();
    for (;;)
        ;
}
int _isatty(int fd) { (void)fd; return 0; }
/* (prototypes exactly as sys/unistd.h declares them: it reaches this file through the toolchain's
 * own headers, so any other spelling is a "conflicting types" error) */
_READ_WRITE_RETURN_TYPE read(int fd, void *buf, size_t len) { (void)fd; (void)buf; (void)len; return 0; }
_READ_WRITE_RETURN_TYPE write(int fd, const void *buf, size_t len)
{
    (void)fd;
    return picorb_hal_write(1, buf, (int)len);
}
int close(int fd) { (void)fd; return -1; }
off_t lseek(int fd, off_t off, int whence) { (void)fd; (void)off; (void)whence; return -1; }
int fstat(int fd, struct stat *st)       /* a character device: stdio line-buffers it, no seeking */
{
    (void)fd;
    memset(st, 0, sizeof *st);
    st->st_mode = S_IFCHR;
    return 0;
}
int kill(pid_t pid, int sig) { (void)pid; (void)sig; return -1; }   /* _kill_r -> kill, abort()'s raise() path */
pid_t getpid(void) { return 1; }                                     /* _getpid_r -> getpid */
void *sbrk(ptrdiff_t incr) { (void)incr; return (void *)-1; }    /* no newlib heap: Estalloc owns heap_pool */

/* -------------------------------------------------------------------------------- picorb_hal_* --- */
static volatile uint32_t irq_nesting;

void picorb_hal_init(void)
{
    RingBuffer_init(stdin_rb, PICORB_STDIN_BUFFER_SIZE);
}

void picorb_hal_enable_irq(void)
{
    if (irq_nesting > 0)
        irq_nesting--;
    if (irq_nesting == 0)
        fm1_irq_on();
}

void picorb_hal_disable_irq(void)
{
    fm1_irq_off();
    irq_nesting++;
}

void picorb_hal_idle_cpu(void)
{
    /* No low-power wait wired up yet (felucca-bsp's idle/sleep primitives aren't explored for
     * this prototype): busy-spin. The 10 kHz timer5 tick still fires and still pumps USB. */
}

/* The console's output is written up to co_pend; ep3_tx() (usb_poll) sends only up to co_w, and
 * cdc_settle() (timer5 ISR, just before usb_poll) moves co_w up to co_pend once the host has had
 * the port open (DTR) for CDC_SETTLE_MS.
 *
 * Why the wait: a terminal program opens /dev/ttyACMn and only then puts the tty in raw mode
 * (tcsetattr), and Linux's tty starts with ECHO on. Whatever reaches the tty between the two is
 * echoed straight back to us. Sent at once on DTR, the boot log queued while the port was closed
 * (up to the ring's 2 KB) lands in exactly that window and comes back as typed input: the shell
 * runs every boot line as a command ("Creating: command not found" ...), echoing each one again
 * as it is "typed" -- the garbled, repeated lines seen on a real FM-1. Reproduced on fm1-emu with
 * a late-opened port whose first ms echo back; see README's CDC section. */
#ifndef CDC_SETTLE_MS
#define CDC_SETTLE_MS 100u
#endif
static volatile uint32_t co_pend;

static void cdc_settle(void)             /* timer5 ISR only: the same context as ep3_tx() */
{
    static uint32_t open_at;
    static bool was_open;
    if (!cdc.dtr) {
        if (was_open)
            co_w = co_r;                 /* the port closed: what it didn't take waits for the next open
                                          * (still in the ring, between co_r and co_pend) */
        was_open = false;
        return;
    }
    if (!was_open) {
        was_open = true;
        open_at = ms;
    }
    if ((uint32_t)(ms - open_at) >= CDC_SETTLE_MS)
        co_w = co_pend;
}

/* Output dropped on a full ring (typically the boot log past the ring's 2 KB, written while no terminal has the
 * port open) is marked where it was cut, once per run of drops, so the cut shows as one instead of reading as
 * garbled output ("Failed to save: /etc/machine-id (undefi$> "). The mark has room kept for it at the ring's end. */
static const char co_mark[] = "\r\n[... output dropped: the console was not being read]\r\n";
#define CO_ROOM (CO_N - (sizeof co_mark - 1))
static bool dropping;

static void cdc_mark_drop(void)
{
    if (dropping)
        return;
    dropping = true;
    for (uint32_t i = 0; i < sizeof co_mark - 1 && co_pend - co_r < CO_N; i++) {
        cdc_out[co_pend % CO_N] = (uint8_t)co_mark[i];
        RING_PUBLISH();
        co_pend++;
    }
}

int picorb_hal_cdc_write(uint8_t itf, const void *buf, int nbytes, uint32_t timeout_ms)
{
    /* Set once a wait for ring space times out; cleared as soon as the host takes anything again.
     * Without it, a host that has stopped reading (Linux's cdc-acm only reads while the tty is
     * open) would cost timeout_ms on every single byte from then on, not once. */
    static bool stalled;
    (void)itf;
    if (nbytes <= 0)
        return 0;
    const uint8_t *p = (const uint8_t *)buf;
    int written = 0;
    while (written < nbytes) {
        /* Not gated on cdc.dtr: SET_CONTROL_LINE_STATE is a few USB frames behind the VM booting
         * and printing its first lines, so dropping until DTR loses exactly that -- the one
         * thing worth seeing. Queued here, they wait in the ring until DTR comes up (usb_poll()
         * only calls ep3_tx() while cdc.dtr is set) and then go out.
         *
         * A full ring waits for usb_poll() (timer5 ISR) to drain it, up to timeout_ms, instead of
         * dropping at once: Shell#show_logo writes each logo row (~80 cells, each with its own
         * 256-colour escape sequence, ~2 KB a row) in one go, faster than USB drains it, and used
         * to lose most of every row past the first ~2 KB. Only while interrupts are on (nothing
         * would drain it otherwise) and the USB device is up. */
        if (co_pend - co_r >= CO_ROOM) {
            if (stalled || irq_nesting > 0 || !usb.up) {
                cdc_mark_drop();
                break;
            }
            uint32_t t0 = fm1_ticks();
            while (co_pend - co_r >= CO_ROOM &&
                   (uint32_t)(fm1_ticks() - t0) < timeout_ms * 1000u * FM1_TICKS_PER_US)
                ;
            if (co_pend - co_r >= CO_ROOM) {
                stalled = true;
                cdc_mark_drop();
                break;
            }
        }
        stalled = false;
        dropping = false;
        cdc_out[co_pend % CO_N] = p[written++];
        RING_PUBLISH();
        co_pend++;                       /* the timer5 ISR moves co_w up to here (cdc_settle) */
    }
    return written;
}

bool picorb_hal_cdc_connected(uint8_t itf)
{
    (void)itf;
    return cdc.dtr != 0;
}

int picorb_hal_write(int fd, const void *buf, int nbytes)
{
    (void)fd;
    /* screen/minicom open the PTY as a raw serial line (that's the point of pointing a terminal
     * program at a device path instead of a pipe): nothing translates "\n" to "\r\n" the way a
     * cooked tty's OPOST/ONLCR would, so a bare "\n" -- all Kernel#puts ever writes -- just drops
     * the cursor a row without returning it to column 0, staircasing every line one column
     * further right than the last. Canonical mode's own line-end echo (this file's
     * canon_process_char) already sends a literal "\r\n", so track the previous byte within this
     * call to avoid doubling it into "\r\r\n" when that 2-byte buffer comes through here too. */
    const uint8_t *p = (const uint8_t *)buf;
    int prev = -1;
    int total = 0;                       /* counts only the caller's own bytes, not our "\r"s --
                                           * a caller comparing this against nbytes to detect a
                                           * short write must not see more than it asked for */
    for (int i = 0; i < nbytes; i++) {
        /* A terminal query (DSR "\e[5n", the cursor position "\e[6n": io-console's
         * IO.wait_terminal/get_cursor_position) written while no terminal has the port open is
         * dropped, not queued: whoever asked has long timed out by the time a terminal opens the
         * port and reads the queued boot log, and the terminal's late answer ("\e[0n") would
         * land in the shell's prompt as typed input ("[0nls: command not found"). */
        if (p[i] == 0x1b && i + 3 < nbytes && p[i + 1] == '[' && (p[i + 2] == '5' || p[i + 2] == '6')
            && p[i + 3] == 'n' && !cdc.dtr) {
            i += 3;
            total += 4;
            continue;
        }
        if (p[i] == '\n' && prev != '\r' && picorb_hal_cdc_write(0, "\r", 1, 500) != 1)
            break;
        if (picorb_hal_cdc_write(0, &p[i], 1, 500) != 1)
            break;
        total++;
        prev = p[i];
    }
    return total;
}

int picorb_hal_flush(int fd)
{
    (void)fd;
    return 0;                            /* usb_poll() (timer5 ISR) drains cdc_out on its own schedule */
}

int picorb_hal_read_available(void)
{
    if (io_raw_q())
        return RingBuffer_data_size(stdin_rb) > 0 ? 1 : 0;
    if (canon_read_pos < canon_len)
        return 1;
    if (RingBuffer_search_char(stdin_rb, '\n') >= 0 || RingBuffer_search_char(stdin_rb, '\r') >= 0
        || RingBuffer_search_char(stdin_rb, 4) >= 0)
        return 1;
    return 0;
}

int picorb_hal_getchar(void)
{
    if (sigint_status == SIG_INT) { sigint_status = SIG_NONE; return 3; }
    if (sigint_status == SIG_TSTP) { sigint_status = SIG_NONE; return 26; }

    if (io_raw_q()) {
        uint8_t ch;
        return RingBuffer_pop(stdin_rb, &ch) ? (int)ch : HAL_GETCHAR_NODATA;
    }

    if (canon_read_pos < canon_len) {
        uint8_t ch = canon_buf[canon_read_pos++];
        if (canon_read_pos >= canon_len)
            canon_len = canon_read_pos = 0;
        return (int)ch;
    }
    if (canon_eof) { canon_eof = false; return HAL_GETCHAR_EOF; }

    uint8_t raw;
    if (!RingBuffer_pop(stdin_rb, &raw))
        return HAL_GETCHAR_NODATA;
    switch (canon_process_char(raw)) {
        case CANON_LINE_READY: return picorb_hal_getchar();
        case CANON_EOF: canon_eof = false; return HAL_GETCHAR_EOF;
        default: return HAL_GETCHAR_NODATA;
    }
}

void picorb_hal_abort(const char *s)
{
    if (s)
        picorb_hal_write(1, s, strlen(s));
    fm1_irq_off();
    for (;;)
        ;
}

/* -------------------------------------------------------------------------------------- boot --- */
extern void isr_timer5(void);            /* chip/fm1_isr.S's FM1_ISR wrapper: saves {psr,rets,reti,r3-r0},
                                          * calls fm1_timer5_irq, restores, csync, rti. A plain C function
                                          * must never be the vector target directly -- its "rts" doesn't
                                          * restore what a real interrupt entry changed (sp swapped to ssp,
                                          * the irq_levels/mode stack), so execution "returns" to garbage
                                          * and keeps running on the 8 KB ssp region forever after. Found by
                                          * tracing a crash whose entry point matched fm1_timer5_irq exactly. */
void fm1_timer5_irq(void)                /* not static: chip/fm1_isr.S's isr_timer5 calls it by name */
{
    static uint32_t sub, last, acc;
    uint32_t t = fm1_ticks();
    fm1_timer5_ack();
    fm1_wdt_feed();
    acc += t - last;
    last = t;
    while (acc >= 1000u * FM1_TICKS_PER_US) {
        acc -= 1000u * FM1_TICKS_PER_US;
        ms++;
        picorb_tick();
    }
    if (++sub >= 5u) {                   /* 2 kHz, as felucca-bsp's own examples poll it */
        sub = 0;
        cdc_settle();
        usb_poll();                      /* returns at once while USB is down; usb_retry is not called
                                          * here but from usb_service (below) */
        while (ci_r != ci_w) {           /* host -> us: feed the VM's stdin */
            uint8_t c = cdc_in[ci_r % CI_N];
            ci_r++;
            picorb_hal_stdin_push(c);
        }
    }
}

#ifndef HEAP_SIZE
#define HEAP_SIZE (192u * 1024u)         /* of the 256 KB RAM window (app.ld); 48 KB ran the real
                                          * R2P2 shell's gembox (littlefs/vfs/shell/gpio/irq/
                                          * watchdog) clean out of heap -- Estalloc's own "Fatal
                                          * error: Out of memory." abort, confirmed by tracing the
                                          * exact HAL call that printed it (lost at the time: USB
                                          * CDC enumeration hadn't gotten far enough to flush it) */
#endif
static uint8_t heap_pool[HEAP_SIZE] __attribute__((aligned(8)));

#include "main_task.c"                   /* generated: tools/gen_main_task.sh (mrbc -Bmain_task) */

/* USB's retry while it is down (no host yet, or unplugged): once a second, usb_start resets the
 * controller and waits 25 ms before attaching again. felucca-bsp means it for the main loop (usb.c:
 * "boot, or main-loop retry while usb.up == 0"; fm1-base's main_fm1.c calls it there), not an
 * interrupt: run from the timer5 ISR, as it used to be, those 25 ms held up every lower-priority
 * interrupt each second, and the audio (picoruby-fm1-bsp's FM1::Audio, prio 3 under timer5's 4)
 * replayed a stale block every second without a USB host. Here it runs in thread context, from
 * the mruby/c scheduler (every scheduler entry: at least each timeslice), with interrupts on: the
 * VM pauses 25 ms a second while USB is down, the interrupts don't. usb_retry itself returns at
 * once while USB is up or until a second has passed.
 *
 * The rest of USB's thread-context work runs here too, as hwtest's main loop does it:
 *   - the installers' handshake (ota_service) and their update (usb.ota_req -> ota_session: it either commits and
 *     resets into the loader, or comes back with nothing written; the VM waits meanwhile, a few seconds);
 *   - the SysEx soft key F0 22 24 35 7D F7 (usb.uboot_req): the chip's update mode, UBOOT, for fm1_rescue.py;
 *   - the boot guard: 2 s after the boot this firmware runs, so the next boot is not a failed one (fm1_cstart). */
static void usb_service(void *ud)
{
    static uint8_t boot_ok;
    (void)ud;
    usb_retry(ms);
    if (usb.uboot_req) {
        static const char msg[] = "\r\n[FM-1] entering UBOOT (the chip's update mode)\r\n";
        picorb_hal_write(1, msg, sizeof msg - 1);
        guard.pending = 0;
        guard.failed = 0;
        fm1_delay_ms(30);                /* (the message out: usb_poll runs meanwhile) */
        fm1_enter_uboot();               /* does not return */
    }
    ota_service();                       /* answers a handshake; other frames in its framing are dropped */
    if (usb.ota_req) {
        usb.ota_req = 0;
        if (flash_ok) {
            if (FM1_audio_stop)
                FM1_audio_stop();        /* (an erase holds the interrupts ~17 ms: the DMA would loop a block) */
            ota_session();               /* commits and resets, or returns with nothing written */
        }
    }
    if (!boot_ok && ms > 2000u) {
        boot_ok = 1;
        guard.pending = 0;
        guard.failed = 0;
    }
}

static void app_main(void)
{
    {
        uint32_t id = fl_jedec();
        flash_ok = id == 0x856014u || id == 0xB36014u;  /* the 1 MiB parts: Puya P25Q80 (stock), UC25HQ80 (newer units) */
        if (flash_ok)
            ota_boot_cleanup();          /* what an interrupted update left in the staging area */
    }
    usb_start();
    /* Temporary diagnostic: fm1_crash (chip/fm1_irq.h) survives in .noinit across the reset a
     * hardware guard trip causes -- print it now, early enough for usb_poll() (started just
     * below) to actually flush it, while investigating a "device left the bus" reset seen right
     * after switching main.c's HEAP_SIZE/app.ld's RAM from 48 KB/96 KB to 192 KB/256 KB. */
    if (fm1_crash.magic == FM1_CRASH_MAGIC) {
        char buf[160];
        int n = snprintf(buf, sizeof buf,
            "\r\nCRASH: count=%u vec=%u pc=%#x rets=%#x emu=%#x dbg=%#x sp=%#x psr=%#x icfg=%#x uptime_ms=%u\r\n",
            (unsigned)fm1_crash.count, (unsigned)fm1_crash.vec, (unsigned)fm1_crash.pc,
            (unsigned)fm1_crash.rets, (unsigned)fm1_crash.emu, (unsigned)fm1_crash.dbg,
            (unsigned)fm1_crash.sp, (unsigned)fm1_crash.psr, (unsigned)fm1_crash.icfg,
            (unsigned)fm1_crash.uptime_ms);
        picorb_hal_write(1, buf, n);
    }
    fm1_timer5_start(isr_timer5, 4);
    fm1_guard_lock_top();
    fm1_irq_enable_all();

    PICORB_ESTALLOC_MRUBYC_INIT(heap_pool, HEAP_SIZE);
    mrbc_init(heap_pool, HEAP_SIZE);
    picorb_scheduler_service_add(usb_service, NULL);
    mrbc_tcb *tcb = mrbc_create_task(main_task, 0);
    if (!tcb) {
        picorb_hal_abort("mrbc_create_task failed\n");
        return;
    }
    picoruby_init_require(&tcb->vm);
    mrbc_run();                          /* does not return */
}

void fm1_cstart(void)
{
    uint32_t *s, *d;
    fm1_time_init();
    fm1_reset_reason();                  /* fm1_boot.p3_rst: Watchdog_caused_reboot() reads it */
    /* 0x0F (32 s, the longest this encoding has -- fm1_sys.h) rather than 0x0D (~8 s): the real
     * R2P2 shell's require chain (numeric-ext, machine, watchdog) runs before main_task.rb ever
     * reaches its own Watchdog.disable call, and loading picoruby-shell's much larger gembox
     * measurably slows the boot's own heavy allocation work (confirmed by tracing a genuine
     * "device left the bus" reset here with the shorter timeout) -- there's no guard against
     * this one firing before Ruby code ever runs. */
    fm1_wdt_arm(0x0F);
    if (guard.magic != 0x48575431u || guard.pending > 1u || guard.failed > 1u) {
        guard.magic = 0x48575431u;
        guard.failed = 0;
        guard.pending = 0;
    }
    if (guard.pending)
        guard.failed++;
    guard.pending = 1;
    if (guard.failed >= 2u) {
        guard.failed = 0;
        guard.pending = 0;
        fm1_enter_uboot();
    }
    fm1_irq_init();
    for (d = _bss_start; d < _bss_end; d++)
        *d = 0;
    for (s = _data_load, d = _data_start; d < _data_end; s++, d++)
        *d = *s;
    for (s = _rt_load, d = _rt_start; d < _rt_end; s++, d++)
        *d = *s;
    fm1_guard_enable(FM1_GUARD_STACK | FM1_GUARD_WRITE | FM1_GUARD_BUS | FM1_GUARD_PC);
    app_main();
    for (;;)
        ;
}
