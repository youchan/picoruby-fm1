#!/bin/sh
# Run a built .fwsc in vendor/fm1-emu (a cycle-level FM-1 emulator, not a recompiled host build: the actual
# pi32v2 binary the JieLi toolchain produced) and check that pressing a key makes a sound and releasing it
# fades. Needs vendor/fm1-emu built (scripts/setup-dev-env.sh: cargo +nightly build --release -p fm1-emu).
#   scripts/emu-smoke-test.sh [FWSC]      (default: apps/keybeep/build/keybeep.fwsc)
set -e
cd "$(dirname "$0")/.."
FWSC="${1:-apps/keybeep/build/keybeep.fwsc}"
EMU=vendor/fm1-emu/target/release/fm1-emu
WAV=$(mktemp /tmp/fm1-emu-smoke-XXXXXX.wav)

[ -x "$EMU" ] || { echo "no $EMU: build it first (cd vendor/fm1-emu && cargo +nightly build --release -p fm1-emu)"; exit 1; }
[ -f "$FWSC" ] || { echo "no $FWSC: build the app first (tools/build.py)"; exit 1; }

# n10: the panel's note key 10 (physical key, not a button: k0..k13 are buttons, n0..n26 the 27 keys),
# held from 500ms to 1200ms.
"$EMU" --fwsc "$FWSC" --keys '500-1200:n10' --ms 2000 --wav "$WAV" --quiet

python3 - "$WAV" << 'EOF'
import sys, wave, array
f = wave.open(sys.argv[1], 'rb')
ch, rate, n = f.getnchannels(), f.getframerate(), f.getnframes()
arr = array.array('h'); arr.frombytes(f.readframes(n))
def peak_at(ms):
    i = int(ms / 1000 * rate) * ch
    seg = arr[i:i + rate * ch // 10]
    return max((abs(x) for x in seg), default=0)
before, during, after = peak_at(200), peak_at(700), peak_at(1700)
print(f"before key: {before}, key held: {during}, after release: {after}")
ok = before < 100 and during > 1000 and after < 100
print("PASS: key press makes a sound, release fades" if ok else "FAIL: unexpected audio levels")
sys.exit(0 if ok else 1)
EOF
rc=$?
rm -f "$WAV"
exit $rc
