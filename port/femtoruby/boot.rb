# First smoke test only: not the real R2P2 shell (mrbgems/picoruby-r2p2/mrblib/main_task.rb), which
# needs Shell.setup_root_volume(:flash, ...) -- a littlefs-backed flash volume we haven't wired up
# yet. This just proves the boot -> VM -> USB CDC console path works at all.
require "machine"   # sets up STDOUT itself; Kernel#puts has nothing to write to without it
puts "Hello from FemtoRuby on a bare M-VAVE FM-1!"
puts "RUBY_ENGINE=#{RUBY_ENGINE rescue 'unknown'}"
# A quiet idle, not a "tick N" heartbeat: that was only ever there to prove the loop keeps
# running across sleep. A real serial console has someone on the other end who didn't ask for
# noise; nothing here yet reads STDIN (the real R2P2 shell will, once it has a flash HAL).
loop { sleep 1 }
