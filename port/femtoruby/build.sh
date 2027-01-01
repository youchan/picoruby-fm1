#!/bin/sh
# Build R2P2/FemtoRuby for the bare M-VAVE FM-1 (felucca-bsp, no fm1-base).
#   JIELI_TOOLCHAIN=.../pi32v2/toolchain ./port/femtoruby/build.sh
# Needs: vendor/picoruby built already for fm1-femtoruby (build_config/fm1-femtoruby.rb), which
# also leaves a host mrbc at vendor/picoruby/build/fm1-femtoruby/bin/mrbc (r2p2.rake's symlink
# trick, done automatically for every cross build).
set -e
TC="${JIELI_TOOLCHAIN:?JIELI_TOOLCHAIN must point at the JieLi Linux toolchain}"
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
BSP="$ROOT/vendor/felucca-bsp"
FM1_GEM="$ROOT/mrbgems/picoruby-fm1-bsp"   # its ports/fm1/*.c: the felucca-bsp side of require "fm1"
PSG_GEM="$ROOT/mrbgems/picoruby-psg"       # its ports/fm1/*.c: require "psg" played through FM1::Audio
PICORUBY="$ROOT/vendor/picoruby"
PRB_BUILD="$PICORUBY/build/fm1-femtoruby"
MRBC="$PRB_BUILD/bin/mrbc"
OUT="$HERE/build"
rm -rf "$OUT"; mkdir -p "$OUT"

[ -x "$MRBC" ] || { echo "no $MRBC: build vendor/picoruby for fm1-femtoruby first (see build_config/fm1-femtoruby.rb; copy it to vendor/picoruby/build_config/ and run MRUBY_CONFIG=build_config/fm1-femtoruby.rb rake from vendor/picoruby)"; exit 1; }

CC="$TC/pi32v2/bin/clang -target pi32v2"
CFLAGS="-mcpu=r3 -mfprev1 -ffp-contract=off -Os -ffunction-sections -fno-builtin -Wall -Wno-unused-function"
DEFINES="-DPICORB_PLATFORM_FM1 -DMRBC_REQUIRE_32BIT_ALIGNMENT=1 -DMRBC_CONVERT_CRLF=1 -DMRBC_USE_MATH=1 \
  -DMRBC_TICK_UNIT=1 -DMRBC_TASK_SCHEDULER_HOOK -DMRBC_TIMESLICE_TICK_COUNT=10 -DNO_CLOCK_GETTIME=1 \
  -DMAX_SYMBOLS_COUNT=2000 -DMRBC_USE_STRING_UTF8 -DPM_ARENA_INITIAL_SIZE=2048 -DPM_CONSTANT_POOL_MIN_CAPACITY=128 \
  -DREGEX_BT_MAX_STACK=4096 -DREGEX_BT_MAX_STEPS=1000000 -DPICORB_ALLOC_ESTALLOC -DPICORB_ALLOC_ALIGN=8 \
  -DPICORB_VM_MRUBYC -DMRBC_SCHEDULER_EXIT=1 -DMRBC_NO_STDIO -DMRBC_ALLOC_LIBC -DDISABLE_MRUBY \
  -DMAX_VM_COUNT=255 -DMAX_REGS_SIZE=255"
# Must match build_config/fm1-femtoruby.rb's conf.cc.defines exactly: this compiles against the same
# libmruby.a, and a mismatch here is an ABI mismatch (struct layouts, MRBC_* behaviour), not a warning.
# Prism's headers moved inside mruby-compiler: lib/prism/include up to picoruby's 2026-12-09
# "sync mruby" (4accf7f9), vendor/prism/include from then on. Use whichever this checkout has.
PRISM_INC="$PICORUBY/mrbgems/mruby-compiler/vendor/prism/include"
[ -f "$PRISM_INC/prism.h" ] || PRISM_INC="$PICORUBY/mrbgems/mruby-compiler/lib/prism/include"
[ -f "$PRISM_INC/prism.h" ] || { echo "no prism.h under $PICORUBY/mrbgems/mruby-compiler/{vendor,lib}/prism/include"; exit 1; }
INCLUDES="-I$TC/pi32v2/include -I$BSP/chip \
  -I$PICORUBY/mrbgems/picoruby-machine/include -I$PICORUBY/mrbgems/picoruby-mrubyc/include \
  -I$PICORUBY/mrbgems/picoruby-mrubyc/lib/mrubyc/src -I$PICORUBY/mrbgems/picoruby-io-console/include \
  -I$PICORUBY/mrbgems/picoruby-watchdog/include -I$PICORUBY/mrbgems/picoruby-gpio/include \
  -I$PICORUBY/mrbgems/picoruby-irq/include -I$PICORUBY/mrbgems/picoruby-random/include \
  -I$PICORUBY/mrbgems/mruby-compiler/include -I$PRISM_INC \
  -I$PICORUBY/build/prism/include -I$PICORUBY/include -I$PRB_BUILD/include \
  -I$PICORUBY/mrbgems/picoruby-littlefs/lib/littlefs"

# The real R2P2 shell (picoruby-r2p2's own main_task.rb), not port/femtoruby/boot.rb's smoke test:
# now that Watchdog/GPIO/IRQ link (main.c, build_config/fm1-femtoruby.rb), this is the entry point
# main_task.rb itself expects (Watchdog.disable, require "shell"/"irq", Shell.setup_root_volume).
# boot.rb is kept for quick console-only smoke testing -- point MAIN_TASK_RB at it instead when
# that's all that's needed (no shell/littlefs/gpio/irq required, build_config/fm1-femtoruby-smoketest.rb).
MAIN_TASK_RB="${MAIN_TASK_RB:-$PICORUBY/mrbgems/picoruby-r2p2/mrblib/main_task.rb}"
echo "-- compiling $(basename "$MAIN_TASK_RB") -> main_task.c"
"$MRBC" -Bmain_task -o "$OUT/main_task.c" "$MAIN_TASK_RB"
cp "$OUT/main_task.c" "$HERE/main_task.c"   # main.c expects it alongside (#include "main_task.c")

echo "-- assembling crt0/vec/isr"
$CC $CFLAGS -c "$BSP/chip/crt0.S" -o "$OUT/crt0.o"
$CC $CFLAGS -c "$BSP/chip/fm1_vec.S" -o "$OUT/vec.o"
$CC $CFLAGS -c "$BSP/chip/fm1_isr.S" -o "$OUT/isr.o"

echo "-- compiling main.c"
$CC $CFLAGS $DEFINES $INCLUDES -c "$HERE/main.c" -o "$OUT/main.o"

echo "-- compiling picoruby-fm1-bsp's ports/fm1"
# The gem's VM bindings are already in libmruby.a (rake built them); this is the C contract they
# call (include/fm1_bsp.h), against felucca-bsp's board headers. No VM headers needed here.
# FM1::LCD's fonts: PicoRuby's Shinonome BDFs (public domain), only the two ASCII sizes as C tables,
# made with picoruby-shinonome's own converter (the gem itself would add ~0.5 MB of JIS tables).
mkdir -p "$OUT/font"
ruby -r "$PICORUBY/mrbgems/picoruby-shinonome/utils/font_convert.rb" -e '
  bdf, out = ARGV
  FontConvert.make(name: "12", w: 6, h: 12, type: :ascii, src: "#{bdf}/shnm6x12a.bdf", dst: "#{out}/ascii_12_table.h")
  FontConvert.make(name: "16", w: 8, h: 16, type: :ascii, src: "#{bdf}/shnm8x16a.bdf", dst: "#{out}/ascii_16_table.h")
' "$PICORUBY/mrbgems/picoruby-shinonome/lib/shinonome-0.9.11/bdf" "$OUT/font"
FM1_OBJS=""
for src in "$FM1_GEM"/ports/fm1/*.c; do
  obj="$OUT/fm1_$(basename "$src" .c).o"
  $CC $CFLAGS -I"$TC/pi32v2/include" -I"$BSP/chip" -I"$BSP/boards/fm1" -I"$FM1_GEM/include" \
    -I"$OUT/font" \
    -c "$src" -o "$obj"
  FM1_OBJS="$FM1_OBJS $obj"
done

echo "-- compiling picoruby-psg's sound engine and ports/fm1"
# The engine is PicoRuby's (vendor/picoruby/mrbgems/picoruby-psg/ports/common/psg.c, unchanged);
# this repository's picoruby-psg adds the mruby/c binding (in libmruby.a) and the FM-1 port, which
# renders the engine into FM1::Audio's block (picoruby-fm1-bsp's include/fm1_bsp.h).
PSG_UP="$PICORUBY/mrbgems/picoruby-psg"
for src in "$PSG_UP/ports/common/psg.c" "$PSG_GEM"/ports/fm1/*.c; do
  obj="$OUT/psg_$(basename "$(dirname "$src")")_$(basename "$src" .c).o"
  $CC $CFLAGS -I"$TC/pi32v2/include" -I"$PSG_UP/include" -I"$FM1_GEM/include" -c "$src" -o "$obj"
  FM1_OBJS="$FM1_OBJS $obj"
done

echo "-- linking"
"$TC/pi32v2/bin/ld" --gc-sections -T "$HERE/app.ld" \
  "$OUT/crt0.o" "$OUT/vec.o" "$OUT/isr.o" "$OUT/main.o" $FM1_OBJS \
  "$PRB_BUILD/lib/libmruby.a" \
  -L"$TC/pi32v2/lib/r3" -L"$TC/pi32v2/lib" -lg -lc -lm -lcompiler_rt \
  -o "$OUT/r2p2-femtoruby-fm1.elf"

echo "-- extracting the flash image"
"$TC/common/bin/objcopy" -O binary -j .text "$OUT/r2p2-femtoruby-fm1.elf" "$OUT/text.bin"
"$TC/common/bin/objcopy" -O binary -j .data "$OUT/r2p2-femtoruby-fm1.elf" "$OUT/data.bin"
"$TC/common/bin/objcopy" -O binary -j .ram_text "$OUT/r2p2-femtoruby-fm1.elf" "$OUT/rt.bin"
python3 - "$TC" "$OUT" <<'PY'
import re, subprocess, sys
tc, out = sys.argv[1:]
syms = subprocess.run([f"{tc}/common/bin/objdump", "-t", f"{out}/r2p2-femtoruby-fm1.elf"],
                      capture_output=True, text=True, check=True).stdout
load = int(re.search(r"^([0-9a-f]+) .*\s_data_load$", syms, re.M).group(1), 16)
rt_load = int(re.search(r"^([0-9a-f]+) .*\s_rt_load$", syms, re.M).group(1), 16)
start = int(re.search(r"^([0-9a-f]+) .*\s_start$", syms, re.M).group(1), 16)
assert start == 0x02000120, hex(start)
img = bytearray(open(f"{out}/text.bin", "rb").read())
data = open(f"{out}/data.bin", "rb").read()
rt = open(f"{out}/rt.bin", "rb").read()
for at, part in sorted([(rt_load, rt), (load, data)]):
    if part:
        assert at - 0x02000120 >= len(img), "sections overlap"
        img += b"\xff" * (at - 0x02000120 - len(img)) + part
img += b"\xff" * (-len(img) % 4)
open(f"{out}/r2p2-femtoruby-fm1.bin", "wb").write(img)
print(f"r2p2-femtoruby-fm1.bin: {len(img)} bytes")

# A second copy for fm1-emu/fm1-live's --bin, not for flashing: --bin always maps its file's byte 0
# at XIP_BASE (0x02000000, fm1-soc/src/lib.rs), but r2p2-femtoruby-fm1.bin's byte 0 is _start
# (0x02000120, matching felucca-bsp's real SPL loader convention, crt0.S's own comment) -- loaded
# raw, every address the emulator computes is 0x120 off, which free-runs through whatever garbage
# sits there and reliably ends in "Decode(UnknownInstruction ...)" within the first few thousand
# instructions, nowhere near anything this port's code actually does. --entry stays 0x02000120 (an
# address *within* this padded file now, not the file's own start):
#   fm1-live --usb --bin r2p2-femtoruby-fm1-emu.bin --entry 0x02000120
with open(f"{out}/r2p2-femtoruby-fm1-emu.bin", "wb") as f:
    f.write(b"\xff" * 0x120 + img)
print(f"r2p2-femtoruby-fm1-emu.bin: {0x120 + len(img)} bytes (fm1-live/fm1-emu testing only)")
PY
