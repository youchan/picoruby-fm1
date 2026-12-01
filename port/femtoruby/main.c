/* SPDX-License-Identifier: MIT */
/* R2P2/FemtoRuby's entry point for the bare M-VAVE FM-1 (felucca-bsp, no fm1-base). Chip bring-up
 * (crt0.S -> fm1_cstart -> here) mirrors felucca-bsp's examples/hwtest exactly, minus the screen,
 * key matrix and ADC (no display wired up): clock/guards are already set up by the time app_main()
 * runs. picorb_hal_* (picoruby-machine/include/hal.h's contract) is implemented here against
 * felucca-bsp's raw USB CDC ring buffers (chip/usb.c's cdc_in/cdc_out), the same way
 * picoruby-machine/ports/rp2040/machine.c does it against TinyUSB -- read that file first if this
 * one needs changing, it is the reference this was adapted from. */
#define FELUCCA_CDC 1
#ifndef FELUCCA_ID
#define FELUCCA_ID "FM-1_9900"          /* a made-up, unused-elsewhere identity for this prototype */
#endif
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
/* textual include, as felucca-bsp's own examples do: our hal.c below reaches
 * cdc_in, cdc_out, ci_r, ci_w, co_r, co_w and cdc.dtr directly, which only works in the same
 * translation unit. */
#include "usb.c"

#include <time.h>
#include <sys/stat.h>
#include "estalloc_mrubyc.h"             /* PICORB_ESTALLOC_MRUBYC_INIT: must run before mrbc_init() */
#include "hal.h"                         /* picoruby-machine: picorb_hal_* -> mrbc_hal_* (PICORB_VM_MRUBYC) */
#include "machine.h"                     /* picoruby-machine: Machine_*, machine_sleep_result_t */
#include "ringbuffer.h"                  /* picoruby-machine: RingBuffer_* (platform-independent) */
#include "io-console.h"                  /* picoruby-io-console: io_raw_q(), io_echo_q() */
#include "picoruby.h"                    /* mrbc_init, mrbc_create_task, mrbc_run, picoruby_init_require */

extern uint32_t _data_start[], _data_end[], _data_load[], _bss_start[], _bss_end[];
extern uint32_t _rt_start[], _rt_end[], _rt_load[];

/* felucca-bsp's own two-bad-boots-in-a-row -> UBOOT guard (examples/hwtest/hwtest.c) */
static volatile struct { uint32_t magic, pending, failed; } guard __attribute__((section(".noinit")));

void fm1_alnk0_irq(void) {}              /* isr_alnk0 is linked but no audio runs */
void fm1_spi1_irq(void) {}               /* isr_spi1 is linked but no SD read-ahead runs */

static void fm1_fault(const fm1_crash_t *c)   /* fm1_irq.h's fault path: no crash screen yet, just say so and reset */
{
    const char msg[] = "\r\n[FM-1] CPU fault, resetting\r\n";
    picorb_hal_write(1, msg, sizeof msg - 1);
    (void)c;
    fm1_reboot();
}

static volatile uint32_t ms;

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
uint32_t Machine_stack_usage(void)
{
    /* Temporary diagnostic, not real stack usage: debug_sie_rd_timeouts -- tests whether sie_rd()'s
     * own busy-wait (chip/usb.c, "while (!fm1_usb_sie_done()) if (!--n) ...") is the thing actually
     * eating every RX interrupt poll, by timing out on every single SIE round trip instead of ever
     * seeing fm1-soc's CON1 done bit go high. */
    return debug_sie_rd_timeouts;
}
bool Machine_set_hwclock(const struct timespec *ts) { (void)ts; return false; }
bool Machine_get_hwclock(struct timespec *ts) { (void)ts; return false; }
void Machine_exit(int status) { (void)status; }
void Machine_reboot(void) { fm1_reboot(); }
uint64_t Machine_uptime_us(void) { return (uint64_t)ms * 1000u; }
void Machine_uptime_formatted(char *buf, int maxlen)
{
    /* Temporary diagnostic (not uptime): felucca-bsp's usb_poll()/sie_rd() counters, chip/usb.c.
     * Kept to 20 bytes (c_Machine_uptime_formatted's own fixed buf[20], picoruby-mrubyc/machine.c --
     * not ours to resize): g=usb.config (0/1 at last poll), o=usb_cdc_on, r=polls that saw a bus
     * reset (iu&0x04), z=polls that saw any RX-pending bit (ir!=0), c=ep3_rx() calls, t=sie_rd()
     * calls that timed out (Machine.stack_usage duplicates t for a second, snprintf-free
     * cross-check). usb.up itself isn't exposed here but stops at 50 consecutive sie_rd/sie_wr
     * timeouts (chip/usb.c). */
    snprintf(buf, (size_t)maxlen, "g%uo%ur%uz%uc%ut%u",
             (unsigned)debug_usb_config, (unsigned)debug_usb_cdc_on,
             (unsigned)debug_bus_reset_polls, (unsigned)debug_ir_nonzero_polls,
             (unsigned)debug_ep3_rx_calls, (unsigned)debug_sie_rd_timeouts);
}
bool Machine_bootsel_pressed_q(void) { return false; }
void Machine_tud_task(void) {}           /* usb_poll() already runs every timer5 tick */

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
#define LFS_RAM_BLOCK_COUNT 8u            /* 8 KB total */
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
/* The usual freestanding-newlib syscall stub set (no real OS underneath): nothing here is on the
 * hot path -- the VM's own allocator (Estalloc, over heap_pool below) never calls malloc, so _sbrk
 * failing closed is deliberate, not a placeholder to come back to. */
void _exit(int status)                  /* newlib's abort() -> _exit(); nothing to return to here */
{
    (void)status;
    fm1_irq_off();
    for (;;)
        ;
}
int _isatty(int fd) { (void)fd; return 0; }
int _read(int fd, char *buf, int len) { (void)fd; (void)buf; (void)len; return 0; }
int _write(int fd, const char *buf, int len) { (void)fd; return picorb_hal_write(1, buf, len); }
int _close(int fd) { (void)fd; return -1; }
long _lseek(int fd, long off, int whence) { (void)fd; (void)off; (void)whence; return -1; }
int _fstat(int fd, struct stat *st) { (void)fd; (void)st; return -1; }
int _kill(int pid, int sig) { (void)pid; (void)sig; return -1; }
int _getpid(void) { return 1; }
void *_sbrk(int incr) { (void)incr; return (void *)-1; }   /* no newlib heap: Estalloc owns heap_pool */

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

int picorb_hal_cdc_write(uint8_t itf, const void *buf, int nbytes, uint32_t timeout_ms)
{
    (void)itf; (void)timeout_ms;
    if (nbytes <= 0)
        return 0;
    const uint8_t *p = (const uint8_t *)buf;
    int written = 0;
    while (written < nbytes) {
        /* Not gated on cdc.dtr: SET_CONTROL_LINE_STATE is a few USB frames behind the VM booting
         * and printing its first lines, so dropping until DTR loses exactly that -- the one
         * thing worth seeing. ep3_tx() (this file's chip/usb.c) sends from this ring whenever
         * there's something in it, DTR or not; a connected terminal was never required for the
         * bytes to actually leave over USB, only for us to decide whether to keep them. Ring
         * overflow (no terminal ever connects) still drops the rest, bounded at CO_N (2048 B). */
        if (co_w - co_r >= CO_N)
            break;
        cdc_out[co_w % CO_N] = p[written++];
        co_w++;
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
        usb_poll();
        if (!usb.up)
            usb_retry(ms);
        while (ci_r != ci_w) {           /* host -> us: feed the VM's stdin */
            uint8_t c = cdc_in[ci_r % CI_N];
            ci_r++;
            picorb_hal_stdin_push(c);
        }
    }
}

#ifndef HEAP_SIZE
#define HEAP_SIZE (48u * 1024u)          /* of the 96 KB RAM window (app.ld); grow into the ~336 KB
                                          * "pool" region above it once this boots */
#endif
static uint8_t heap_pool[HEAP_SIZE] __attribute__((aligned(8)));

#include "main_task.c"                   /* generated: tools/gen_main_task.sh (mrbc -Bmain_task) */

static void app_main(void)
{
    usb_start();
    fm1_timer5_start(isr_timer5, 4);
    fm1_guard_lock_top();
    fm1_irq_enable_all();

    PICORB_ESTALLOC_MRUBYC_INIT(heap_pool, HEAP_SIZE);
    mrbc_init(heap_pool, HEAP_SIZE);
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
    fm1_wdt_arm(0x0D);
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
