MRuby::CrossBuild.new("fm1-picoruby") do |conf|
  # PicoRuby (full mruby VM) for the M-VAVE FM-1, on felucca-bsp directly. Same console-only scope as
  # build_config/fm1-femtoruby.rb; see that file for the felucca-bsp-vs-fm1-base rationale. This is the
  # heavier VM (real GC, more complete Ruby semantics) -- build this one, or fm1-femtoruby.rb, not both
  # into one firmware: PICORB_VM_MRUBY and PICORB_VM_MRUBYC are compile-time exclusive.
  #   JIELI_TOOLCHAIN=.../pi32v2/toolchain MRUBY_CONFIG=build_config/fm1-picoruby.rb rake   (run from vendor/picoruby)
  jieli = ENV['JIELI_TOOLCHAIN'] or raise "set JIELI_TOOLCHAIN (vendor/fm1-base/.toolchain/jieli/toolchain)"

  conf.toolchain :clang
  conf.cc.command = "#{jieli}/pi32v2/bin/clang"
  conf.linker.command = "#{jieli}/pi32v2/bin/clang"
  conf.archiver.command = "#{jieli}/pi32v2/bin/ar"
  conf.cc.host_command = "gcc"

  conf.cc.flags.flatten!
  conf.cc.flags << "-target" << "pi32v2"
  conf.cc.flags << "-mcpu=r3"
  conf.cc.flags << "-mfprev1"
  conf.cc.flags << "-ffp-contract=off"
  conf.cc.flags << "-Os"
  conf.cc.flags << "-ffunction-sections"
  conf.cc.flags << "-fno-builtin"
  conf.cc.flags << "-Wall"
  conf.cc.flags << "-Wno-unused-function"
  conf.cc.include_paths << "#{jieli}/pi32v2/include"

  conf.cc.defines << "PICORB_PLATFORM_FM1"
  conf.cc.defines << "MRB_TICK_UNIT=1"
  conf.cc.defines << "MRB_TIMESLICE_TICK_COUNT=10"
  conf.cc.defines << "MRB_UTF8_STRING"
  conf.cc.defines << "MRB_INT32"           # mrb_value stays 4 bytes; an Integer past 31 bits is heap RInteger
  conf.cc.defines << "MRB_WORD_BOXING"
  conf.cc.defines << "MRB_32BIT"
  conf.cc.defines << "MRB_USE_CUSTOM_RO_DATA_P"
  conf.cc.defines << "MRB_LINK_TIME_RO_DATA_P"
  conf.cc.defines << "NO_CLOCK_GETTIME=1"
  conf.cc.defines << "MRB_USE_C_STACK_CHECK"
  conf.cc.defines << "PM_ARENA_INITIAL_SIZE=2048"
  conf.cc.defines << "PM_CONSTANT_POOL_MIN_CAPACITY=128"
  conf.cc.defines << "REGEX_BT_MAX_STACK=4096"
  conf.cc.defines << "REGEX_BT_MAX_STEPS=1000000"

  conf.picoruby

  conf.gem gemdir: "#{MRUBY_ROOT}/mrbgems/picoruby-mruby/lib/mruby/mrbgems/mruby-bigint"
  conf.gembox "minimum"
  conf.gembox "core"
  conf.gembox "stdlib"
  conf.gembox "shell"
  # Not yet: picoruby-fm1-bsp (require "fm1") has no mruby VM binding until this VM has an FM-1 port.
end
