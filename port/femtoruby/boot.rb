# First smoke test only: not the real R2P2 shell (mrbgems/picoruby-r2p2/mrblib/main_task.rb), which
# needs Shell.setup_root_volume(:flash, ...) -- a littlefs-backed flash volume we haven't wired up
# yet. This proves the boot -> VM -> USB CDC console path both ways: STDOUT (the banner below) and
# now STDIN too.
#
# STDIN.read_nonblock(1) + sleep_ms, not Kernel#gets: gets' native c_gets busy-waits inside ONE
# call to picorb_hal_getchar until a full line arrives, never returning control to the mruby/c
# bytecode dispatcher while it waits. read_nonblock makes exactly one picorb_hal_getchar call and
# returns right away (nil if nothing's queued yet), the same pattern picoruby-io-console's own
# IO#getch uses -- the VM gets back to its own loop between polls instead of parking inside one
# native call for an unbounded time.
require "machine"   # sets up STDIN/STDOUT itself; Kernel#puts has nothing to write to without it
puts "Hello from FemtoRuby on a bare M-VAVE FM-1!"
puts "RUBY_ENGINE=#{RUBY_ENGINE rescue 'unknown'}"
puts "Type something and press Enter (echoed back -- not a real shell yet)."
buf = ""
loop do
  c = STDIN.read_nonblock(1)
  if c.nil?
    sleep_ms 30
  else
    buf << c
    if c == "\n" || c == "\r"
      puts "echo: #{buf.chomp}"
      buf = ""
    end
  end
end
