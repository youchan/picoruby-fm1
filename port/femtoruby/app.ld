/* SPDX-License-Identifier: MPL-2.0 */
/* Memory map for R2P2/FemtoRuby on the bare FM-1 (felucca-bsp, no fm1-base). Copied from
 * felucca-bsp's examples/hwtest/app.ld (the proven, working layout): same XIP/RAMTEXT/NOINIT
 * regions and stack placement. RAM is now 256 KB, not hwtest's original conservative 96 KB:
 * growing the real R2P2 shell's gembox (littlefs/vfs/shell/gpio/irq/watchdog, port/femtoruby/
 * build.sh) past the smoke test's "minimum" ran its 48 KB heap_pool (main.c) out of memory
 * outright -- Estalloc's own "Fatal error: Out of memory." abort, not a slow boot -- confirmed by
 * tracing the exact HAL call that printed it. 256 KB borrows from the ~336 KB "pool" region above
 * the old 96 KB window (0x01C20000..0x01C74000, fm1-base's own name for it) that stops well short
 * of the real boundary, _guard0 below (the user stack's own guard page). Now 384 KB: +128 KB for
 * main.c's littlefs RAM disk, which the real shell does format, mount and fill with its /bin
 * executables -- ~48 KB of that pool is still unclaimed here for whatever grows next. */
MEMORY
{
    /* Widened from hwtest's 0x8DFBC (~567 KB, fm1-base's usual app-slot convention, which reserves
     * room for its own update loader and a second OTA copy): this prototype has no OTA/update
     * support at all yet, so it can use flash up to fm1-base's own PLAT_DATA_HI (0xE0000, the
     * largest app_end fm1-base itself ever grows to) without colliding with anything -- not a
     * final answer, just enough room to see whether the full VM (parser included) boots at all.
     * The FemtoRuby build (minimum+core+stdlib+shell, with the on-board Prism compiler) overflowed
     * the narrower region by ~155 KB; this fits it with headroom to spare. */
    XIP    (rx)  : ORIGIN = 0x02000120, LENGTH = 0xDFEE0
    RAMTEXT (rwx): ORIGIN = 0x01C00000, LENGTH = 0x6000
    RAM    (rwx) : ORIGIN = 0x01C08000, LENGTH = 384K   /* +128 KB: main.c's littlefs RAM disk */
    NOINIT (rw)  : ORIGIN = 0x01C7C000, LENGTH = 0x3D50
}
SECTIONS
{
    .text : { KEEP(*(.text.crt0)) *(.text*) *(.rodata*) . = ALIGN(4); _etext = .; } > XIP
    .ram_text : { _rt_start = .; KEEP(*(.ram_text*))
                  . = ALIGN(4); _c1_start = .; KEEP(*(.c1_text*)) . = ALIGN(4); _c1_end = .;
                  _rt_end = .; } > RAMTEXT AT > XIP
    _rt_load = LOADADDR(.ram_text);
    .data : { . = ALIGN(4); _data_start = .; *(.data*) *(.sdata*) . = ALIGN(4); _data_end = .; } > RAM AT > XIP
    _data_load = LOADADDR(.data);
    .bss (NOLOAD) : { _bss_start = .; *(.bss*) *(.sbss*) *(COMMON) . = ALIGN(4); _bss_end = .; } > RAM
    .noinit (NOLOAD) : { *(.noinit*) } > NOINIT
    _guard0 = 0x01C74000; _ustack_lo = 0x01C74100; _ustack_top = 0x01C7A000;
    _guard1 = 0x01C7A000; _sstack_lo = 0x01C7A100; _sstack_top = 0x01C7C000;
    /DISCARD/ : { *(.comment) *(.note*) }
}
