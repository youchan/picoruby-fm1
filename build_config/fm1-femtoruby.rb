MRuby::CrossBuild.new("fm1-femtoruby") do |conf|
  # FemtoRuby (mruby/c VM) for the M-VAVE FM-1, on felucca-bsp directly (no fm1-base: no screen/BLE/audio-engine
  # assumptions, just the chip's boot/clock/USB/timer). felucca-bsp's own hwtest example is ~19 KB built the same
  # way, so there's room here for the full VM including its on-board compiler (Prism) -- no need to strip the
  # REPL/parser to fit, unlike when this sat on top of fm1-base.
  #   JIELI_TOOLCHAIN=.../pi32v2/toolchain MRUBY_CONFIG=build_config/fm1-femtoruby.rb rake   (run from vendor/picoruby)
  jieli = ENV['JIELI_TOOLCHAIN'] or raise "set JIELI_TOOLCHAIN (vendor/fm1-base/.toolchain/jieli/toolchain)"

  conf.toolchain :clang
  conf.cc.command = "#{jieli}/pi32v2/bin/clang"
  conf.linker.command = "#{jieli}/pi32v2/bin/clang"
  conf.archiver.command = "#{jieli}/pi32v2/bin/ar"
  conf.cc.host_command = "gcc"

  conf.cc.flags.flatten!
  conf.cc.flags << "-target" << "pi32v2"
  conf.cc.flags << "-mcpu=r3"            # fm1-base's CPU codename for the FM-1's core (tools/build.py)
  conf.cc.flags << "-mfprev1"
  conf.cc.flags << "-ffp-contract=off"
  conf.cc.flags << "-Os"
  conf.cc.flags << "-ffunction-sections"
  conf.cc.flags << "-fno-builtin"
  conf.cc.flags << "-Wall"
  conf.cc.flags << "-Wno-unused-function"
  conf.cc.include_paths << "#{jieli}/pi32v2/include"   # the toolchain's own newlib headers; clang doesn't find
                                                        # them on its own even through pi32v2/bin/cc

  conf.cc.defines << "PICORB_PLATFORM_FM1"
  conf.cc.defines << "MRBC_REQUIRE_32BIT_ALIGNMENT=1"
  conf.cc.defines << "MRBC_CONVERT_CRLF=1"
  conf.cc.defines << "MRBC_USE_MATH=1"
  conf.cc.defines << "MRBC_TICK_UNIT=1"
  conf.cc.defines << "MRBC_TASK_SCHEDULER_HOOK"
  conf.cc.defines << "MRBC_TIMESLICE_TICK_COUNT=10"
  conf.cc.defines << "NO_CLOCK_GETTIME=1"
  conf.cc.defines << "MAX_SYMBOLS_COUNT=2000"
  conf.cc.defines << "MRBC_USE_STRING_UTF8"
  conf.cc.defines << "PM_ARENA_INITIAL_SIZE=2048"
  conf.cc.defines << "PM_CONSTANT_POOL_MIN_CAPACITY=128"
  conf.cc.defines << "REGEX_BT_MAX_STACK=4096"
  conf.cc.defines << "REGEX_BT_MAX_STEPS=1000000"

  conf.femtoruby

  conf.gembox "minimum"   # includes the on-board compiler (Prism): R2P2's shell can eval typed-in Ruby
  conf.gembox "core"
  conf.gembox "stdlib"
  conf.gembox "shell"     # picoruby-shell + picoline: the R2P2 REPL itself, over whatever console HAL provides
  # picoruby-shell's shell.rb requires 'gpio' in the *same* begin/rescue as 'littlefs'/'vfs': without it,
  # those silently fall back to plain Dir instead of the flash-backed root volume Shell.setup_root_volume
  # needs. picoruby-irq is picoruby-gpio's own dependency (its GPIO-interrupt event bridge). Neither gem
  # itself needs a fm1-specific C port directory -- port/femtoruby/main.c implements their few required
  # C functions directly, the same way it already does for picoruby-machine/picoruby-io-console.
  conf.gem core: 'picoruby-gpio'
  conf.gem core: 'picoruby-irq'
  # This repository's own gem: require "fm1" -> module FM1 (the board's keys/LEDs/panel/jack...).
  # Its ports/fm1/*.c (the felucca-bsp side) is compiled by port/femtoruby/build.sh, not by rake.
  conf.gem gemdir: File.expand_path("../../mrbgems/picoruby-fm1-bsp", MRUBY_ROOT)
  # require "midibase" / "midibase-mml": PicoRuby's MIDI layer and MML sequencer on mruby/c (this
  # repository's mrbgems/picoruby-midibase*: symlinks to PicoRuby's Ruby, which is mruby-VM-only
  # upstream). PSG::Synth needs them.
  conf.gem gemdir: File.expand_path("../../mrbgems/picoruby-midibase", MRUBY_ROOT)
  conf.gem gemdir: File.expand_path("../../mrbgems/picoruby-midibase-mml", MRUBY_ROOT)
  # require "psg": PicoRuby's picoruby-psg on the mruby/c VM, playing through FM1::Audio (this
  # repository's mrbgems/picoruby-psg; PicoRuby's own is for the mruby VM only). Its sound engine
  # and ports/fm1 are compiled by port/femtoruby/build.sh, as picoruby-fm1-bsp's ports/fm1 is.
  conf.gem gemdir: File.expand_path("../../mrbgems/picoruby-psg", MRUBY_ROOT)
  # require "task-new": Task.new(*args) { |*args| ... }, which mruby/c's Task lacks (this repository's
  # mrbgems/picoruby-task-new). PSG::Synth and MIDIBASE::MML::Player start their loops with it.
  conf.gem gemdir: File.expand_path("../../mrbgems/picoruby-task-new", MRUBY_ROOT)
  # Not yet: "peripherals" / "peripheral_utils" (UART/I2C/... Ruby wrappers beyond plain GPIO) need their
  # own ports/fm1 C files, which don't exist yet; picoruby-shinonome (fonts) and picoruby-keyboard need a
  # display/USB keyboard we haven't wired up. Console-only R2P2 first.
end
