# PSG::Synth on the mruby/c VM. Loaded after synth.rb (files load in name order), so these replace
# synth.rb's:
#   - start: the block gets the synth as its argument rather than from the local variable around
#     it, which a picoruby-task-new task can't see (see that gem);
#   - current_time_us: Machine.uptime_us, without synth.rb's defined?(Machine), which mrbc compiles
#     to a call of __defined_const? that mruby/c doesn't have (the synth task died on it).
require "machine"
require "task-new"

module PSG
  class Synth
    def start
      @task = Task.new(self, name: "PSG::Synth") { |synth| synth.run }
      self
    end

    private def current_time_us
      Machine.uptime_us
    end
  end
end
