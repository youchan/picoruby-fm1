#!/usr/bin/env bash
# Build the browser emulator into web/dist (or $1): fm1-emu's wasm (vendor/fm1-emu/crates/fm1-web,
# with the USB CDC console exports), its JIT host (web/jit.js), the page and the R2P2 shell image.
#   ./scripts/build-web.sh && (cd web/dist && python3 -m http.server 8650)
#   -> http://localhost:8650
# Needs: rustup's nightly with the wasm32 target (rustup +nightly target add wasm32-unknown-unknown),
# and port/femtoruby/build.sh run first for the image.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
OUT="${1:-$ROOT/web/dist}"
EMU="$ROOT/vendor/fm1-emu"
IMG="$ROOT/port/femtoruby/build/r2p2-femtoruby-fm1-emu.bin"

# as fm1-emu's own web/build.sh: one codegen unit, the function table exported for the JIT
export CARGO_PROFILE_RELEASE_CODEGEN_UNITS=1
export RUSTFLAGS="${RUSTFLAGS:-} -Cllvm-args=-inline-threshold=2000 -Clink-arg=--export-table -Clink-arg=--growable-table"
(cd "$EMU" && cargo +nightly build --release -p fm1-web --target wasm32-unknown-unknown --target-dir target/wasm)

mkdir -p "$OUT"
cp "$EMU/target/wasm/wasm32-unknown-unknown/release/fm1_web.wasm" "$EMU/web/jit.js" "$OUT/"
cp "$ROOT/web/index.html" "$ROOT/web/worker.js" "$OUT/"
if [ -f "$IMG" ]; then
  cp "$IMG" "$OUT/"
else
  echo "warning: no $IMG (run port/femtoruby/build.sh); the page will have nothing to boot" >&2
fi
ls -la "$OUT" | grep -v "^total"
