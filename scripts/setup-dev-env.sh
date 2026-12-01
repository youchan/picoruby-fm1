#!/bin/sh
# Bootstrap the PicoRuby-on-M-VAVE-FM1 dev environment.
#   - vendor/fm1-base   : felucca-bsp based firmware base (BSP + build tooling for the FM-1); kept
#                         around for its toolchain setup script and a built loader/ota.bin, even
#                         though port/ itself targets felucca-bsp directly, not fm1-base's app model
#   - vendor/felucca-bsp: the chip/board support fm1-base sits on; port/ builds straight on this,
#                         skipping fm1-base's screen/BLE/audio-engine app model entirely
#   - vendor/picoruby   : PicoRuby/FemtoRuby core, cross-compiled for pi32v2 (build_config/fm1-*.rb)
#   - vendor/fm1-base/.toolchain : JieLi's pi32v2 clang 4.0.1 toolchain + the 3 AC79 SDK files, fetched
#     by fm1-base's own setup_toolchain.sh (hash-checked, self-contained, no $HOME writes)
#   - vendor/fm1-emu    : a cycle-level FM-1 (pi32v2) emulator, to run a built .fwsc without real
#                         hardware. A git submodule (not a plain clone like the others): we're adding
#                         USB CDC support here to upstream, so unlike the rest of vendor/ it carries
#                         local commits and needs its exact commit pinned. Tracked against our own
#                         fork (origin); joakimeriksson/fm1-emu is set up as the "upstream" remote.
set -e
cd "$(dirname "$0")/.."

mkdir -p vendor

if [ ! -d vendor/fm1-base ]; then
    git clone --recursive https://github.com/charlesvestal/fm1-base vendor/fm1-base
fi

if [ ! -d vendor/felucca-bsp ]; then
    git clone https://github.com/hugelton/felucca-bsp vendor/felucca-bsp
fi

# Temporary: counters tracking usb_poll()/ep3_rx()'s own view of the EP3 RX interrupt bit,
# chip/usb.c. Added while tracking down why typed input over the USB CDC console never reaches
# the VM (output works fine; fm1-emu's own emulation of the bit is verified correct by a unit
# test, cdc_over_ep3_reaches_the_ep3_rx_dma_address in vendor/fm1-emu -- so whatever is eating
# it sits somewhere in this file, not there) -- see port/femtoruby/debug/boot-rx-diag.rb for the
# boot.rb that reads them back out through Machine.uptime_formatted/stack_usage. Remove this
# patch (and that file) once that investigation concludes.
git -C vendor/felucca-bsp apply --check -R "$(realpath patches/felucca-bsp-usb-rx-debug.patch)" >/dev/null 2>&1 || \
    git -C vendor/felucca-bsp apply "$(realpath patches/felucca-bsp-usb-rx-debug.patch)"

if [ ! -d vendor/picoruby ]; then
    git clone https://github.com/picoruby/picoruby vendor/picoruby
fi

# picoruby-machine's Machine.posix? guesses "not one of these known embedded platforms, so
# it must be POSIX" -- wrong for our new "fm1" RUBY_PLATFORM (Platform_name in port/femtoruby/
# main.c), and sends Kernel#gets/#getc down a $stdin.fileno path our minimal IO class doesn't
# have, raising NoMethodError instead of reading a line.
git -C vendor/picoruby apply --check -R "$(realpath patches/picoruby-machine-fm1-posix.patch)" >/dev/null 2>&1 || \
    git -C vendor/picoruby apply "$(realpath patches/picoruby-machine-fm1-posix.patch)"

git submodule update --init vendor/fm1-emu
if ! git -C vendor/fm1-emu remote | grep -q '^upstream$'; then
    git -C vendor/fm1-emu remote add upstream https://github.com/joakimeriksson/fm1-emu
fi

(cd vendor/fm1-base && ./tools/setup_toolchain.sh --only jieli,ac79-sdk)

# fm1-emu's fm1-core crate uses an unstable `if let` guard: needs nightly.
if command -v rustup >/dev/null 2>&1; then
    rustup toolchain install nightly >/dev/null
    (cd vendor/fm1-emu && cargo +nightly build --release -p fm1-emu)
else
    echo "no rustup: install Rust (https://rustup.rs) and nightly to build vendor/fm1-emu"
fi

echo
echo "done. to build fm1-base's template firmware as a smoke test:"
echo "  cd vendor/fm1-base"
echo "  JIELI_TOOLCHAIN=\$PWD/.toolchain/jieli/toolchain AC79_SDK=\$PWD/.toolchain/ac79-sdk python3 tools/build.py template --no-ble"
echo
echo "to run a built .fwsc in the emulator instead of real hardware, see scripts/emu-smoke-test.sh"
