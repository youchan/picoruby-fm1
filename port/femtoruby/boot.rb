# First smoke test only: not the real R2P2 shell (mrbgems/picoruby-r2p2/mrblib/main_task.rb), which
# needs Shell.setup_root_volume(:flash, ...) -- a littlefs-backed flash volume we haven't wired up
# yet. This just proves the boot -> VM -> USB CDC console path works at all.
require "machine"
STDOUT = IO.new   # Kernel#puts has nothing to write to otherwise (NoMethodError, not a silent no-op)
puts "Hello from FemtoRuby on a bare M-VAVE FM-1!"
puts "RUBY_ENGINE=#{RUBY_ENGINE rescue 'unknown'}"
n = 0
loop do
  puts "tick #{n}"
  n += 1
  sleep 1
end
