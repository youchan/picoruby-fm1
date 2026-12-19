# MIDIBASE::MML::Player#start on the mruby/c VM. Loaded after player.rb (files load in name order),
# so this start replaces that one. The block gets the player as its argument rather than from the
# local variable around it: a picoruby-task-new task can't see that variable (see that gem).
require "task-new"

module MIDIBASE
  module MML
    class Player
      def start
        @task = Task.new(self, name: "MML::Player") { |player| player.run }
        self
      end
    end
  end
end
