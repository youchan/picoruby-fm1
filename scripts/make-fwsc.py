#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Package R2P2/FemtoRuby for an FM-1 install: port/femtoruby/build/r2p2-femtoruby-fm1.bin -> a .fwsc.

  JIELI_TOOLCHAIN=.../toolchain python3 scripts/make-fwsc.py [--app BIN] [--out FWSC] [--app-end 0xE0000]

What it does, the way fm1-base's tools/build.py does it for its own apps:

  1. builds felucca-bsp's update loader (vendor/felucca-bsp/loader) with FL_APP_END = the app area's end, so the
     loader writes the whole bigger area, and wraps it into ota.bin (build.py's build_loader / ldr_wrap);
  2. packs the app and ota.bin with fm1-base's tools/fm1pkg_make.py --app-end.

The app is bigger than the normal app area [0x4000, 0x93000) allows (581,564 B), so it takes a bigger slot
(fm1-base README "A bigger app slot"): [0x4000, app_end), app.bin up to app_end - 0x5044 B. 0xE0000 (the most it can
be) gives 896,956 B. An install writes that whole area: whatever the FM-1 kept there (the stock firmware's or
another firmware's saves) is gone. The bootloader below 0x4000 and the device's data above 0xE0000 stay.

Needs the AC79 SDK's three files (vendor/fm1-base/.toolchain/ac79-sdk, scripts/setup-dev-env.sh) and the JieLi
toolchain.
"""
import argparse
import os
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BSP = ROOT / "vendor" / "felucca-bsp"
FM1_BASE_TOOLS = ROOT / "vendor" / "fm1-base" / "tools"
sys.path.insert(0, str(FM1_BASE_TOOLS))
import lz4blk          # noqa: E402  (fm1-base: the LZ4 block format the loader's wrapper uses)
import fm1pkg_make     # noqa: E402  (fm1-base: the package)

# as fm1-base's tools/build.py
LOADER_LOAD = 0x01C0A800
LOADER_NAME = b"usb_hid_ota.bin"     # the file name the SPL looks for
CFLAGS = ["-target", "pi32v2", "-Os", "-ffunction-sections", "-fno-builtin", "-Wall", "-Wno-unused-function"]
APP_END_MIN, APP_END_MAX = 0x93000, 0xE0000


def crc16(data, c=0):
    for b in data:
        c ^= b << 8
        for _ in range(8):
            c = ((c << 1) ^ 0x1021) if c & 0x8000 else c << 1
        c &= 0xFFFF
    return c


def ldr_head(dcrc, a, b, attr, name):
    body = struct.pack("<HIIBBH16s", dcrc, a, b, attr, 0, 0, name)
    return struct.pack("<H", crc16(body)) + body


def ldr_wrap(image):
    """ota.bin = outer JLFS head (32 B) + inner head (32 B, load address) +
    blocks [clen u32][dlen u32][LZ4 block], dlen 4096 except the last (fm1-base build.py)"""
    blocks = bytearray()
    for i in range(0, len(image), 4096):
        raw = image[i:i + 4096]
        c = lz4blk.compress(raw)
        if len(c) > 4096 or lz4blk.decompress(c) != raw:
            raise SystemExit(f"loader: block {i // 4096} does not compress below 4096 B")
        blocks += struct.pack("<II", len(c), len(raw)) + c
    inner = ldr_head(crc16(image), len(image), LOADER_LOAD, 0, LOADER_NAME)
    body = inner + bytes(blocks)
    return ldr_head(crc16(body), 0x20, len(body), 0x41, LOADER_NAME) + body


def run(*cmd):
    r = subprocess.run([str(c) for c in cmd], capture_output=True, text=True)
    if r.returncode:
        sys.stderr.write(r.stdout + r.stderr)
        raise SystemExit(f"failed: {cmd[0]}")
    return r.stdout


def build_loader(tc, out, app_end):
    out.mkdir(parents=True, exist_ok=True)
    src = BSP / "loader"
    cc = tc / "pi32v2" / "bin" / "clang"
    flags = [*CFLAGS, f"-I{BSP / 'chip'}", f"-I{BSP / 'boards' / 'fm1'}",
             "-DLDR_SLOT_SWITCH=1",               # erase an installed bigger app's code above this one's end
             f"-DFL_APP_END={app_end:#x}u"]       # the app's slot: the loader writes all of it
    run(cc, "-target", "pi32v2", "-c", src / "crt0_ldr.S", "-o", out / "crt0_ldr.o")
    run(cc, *flags, "-c", src / "loader.c", "-o", out / "loader.o")
    elf = out / "loader.elf"
    run(tc / "pi32v2" / "bin" / "ld", "--gc-sections", "-e", "_start", "-T", src / "loader.ld",
        out / "crt0_ldr.o", out / "loader.o", "-o", elf)
    run(tc / "common" / "bin" / "objcopy", "-O", "binary", "-j", ".text", elf, out / "loader.bin")
    for ln in run(tc / "common" / "bin" / "objdump", "-h", elf).splitlines():   # it rewrites the flash: nothing
        p = ln.split()                                                          # may run from XIP
        if len(p) > 4 and p[1].startswith(".") and int(p[3], 16) >= 0x02000000 and int(p[2], 16):
            raise SystemExit(f"loader: section {p[1]} at {p[3]} is outside RAM")
    image = (out / "loader.bin").read_bytes()
    if not image or len(image) > 0x14000:
        raise SystemExit("loader: image empty or too big")
    ota = ldr_wrap(image)
    (out / "ota.bin").write_bytes(ota)
    print(f"loader   {out / 'ota.bin'}  {len(ota)} B (image {len(image)} B, FL_APP_END {app_end:#x})")
    return out / "ota.bin"


def firmware_id():
    """FELUCCA_ID in port/femtoruby/main.c: the identity the firmware answers the installers' handshake with. The
    package must carry the same one: after an install, fm1_install.py checks that the FM-1 reports it"""
    import re
    m = re.search(r'#define FELUCCA_ID "([^"]+)"', (ROOT / "port" / "femtoruby" / "main.c").read_text())
    if not m:
        raise SystemExit("no FELUCCA_ID in port/femtoruby/main.c")
    return m[1]


def main():
    build = ROOT / "port" / "femtoruby" / "build"
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--app", type=Path, default=build / "r2p2-femtoruby-fm1.bin")
    ap.add_argument("--out", type=Path, default=build / "r2p2-femtoruby-fm1.fwsc")
    ap.add_argument("--app-end", type=lambda s: int(s, 0), default=APP_END_MAX)
    ap.add_argument("--product", default=None,
                    help="the package identity (default: port/femtoruby/main.c's FELUCCA_ID, which it must equal)")
    a = ap.parse_args()
    ident = firmware_id()
    if a.product is None:
        a.product = ident
    elif a.product != ident:
        print(f"warning: --product {a.product} is not the firmware's FELUCCA_ID {ident}: an install will report "
              "the identity as wrong after the restart", file=sys.stderr)

    tc = Path(os.environ.get("JIELI_TOOLCHAIN") or ROOT / "vendor/fm1-base/.toolchain/jieli/toolchain")
    if not (tc / "pi32v2" / "bin" / "clang").exists():
        raise SystemExit(f"no JieLi toolchain at {tc}: set JIELI_TOOLCHAIN")
    if a.app_end % 0x1000 or not APP_END_MIN <= a.app_end <= APP_END_MAX:
        raise SystemExit(f"--app-end {a.app_end:#x}: a 4 KiB boundary from {APP_END_MIN:#x} up to {APP_END_MAX:#x}")
    app = a.app.read_bytes()
    slot = fm1pkg_make.app_slot(a.app_end)
    if len(app) > slot:
        raise SystemExit(f"app is {len(app)} B, the slot up to {a.app_end:#x} is {slot} B")
    print(f"app      {a.app}  {len(app)} B of {slot} B (area [0x4000, {a.app_end:#x}))")

    ota = build_loader(tc, a.out.parent / "loader", a.app_end)
    pkg = fm1pkg_make.ufw(fm1pkg_make.flash_image(app, fm1pkg_make.KEY, a.app_end), ota.read_bytes(), a.product)
    a.out.write_bytes(pkg)
    print(f"package  {a.out}  {len(pkg)} B, identity {a.product}")


if __name__ == "__main__":
    main()
