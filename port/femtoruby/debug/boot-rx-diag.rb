require "machine"
puts "Hello from FemtoRuby on a bare M-VAVE FM-1!"
puts "RUBY_ENGINE=#{RUBY_ENGINE rescue 'unknown'}"
puts "cross-check diagnostic: #{Machine.uptime_formatted} stack_usage=#{Machine.stack_usage}"
STDIN.raw!
i = 0
loop do
  c = STDIN.read_nonblock(1)
  puts "got byte: #{c.ord}" unless c.nil?
  i += 1
  puts "diag: #{Machine.uptime_formatted} su=#{Machine.stack_usage}" if i % 20 == 0
  sleep_ms 50
end
