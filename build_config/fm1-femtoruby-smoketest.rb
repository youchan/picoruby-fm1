MRuby::CrossBuild.new("fm1-femtoruby-smoketest") do |conf|
  # Smoke-test cut of fm1-femtoruby.rb: "minimum" only (the VM + its on-board compiler), no "core"
  # (drops picoruby-littlefs/vfs/watchdog, which need a flash HAL -- littlefs_hal_init_config and
  # friends -- not written yet) and no "stdlib"/"shell" (picoruby-shell is a disk-backed shell, same
  # problem one level up). Enough to prove boot -> VM -> USB CDC console works at all, running
  # port/femtoruby/boot.rb instead of the real R2P2 shell. Promote back to fm1-femtoruby.rb once
  # port/femtoruby/main.c grows a real flash HAL.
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

  conf.gem core: 'picoruby-require'
  conf.gem core: 'picoruby-machine'
  conf.gembox "minimum"
end
