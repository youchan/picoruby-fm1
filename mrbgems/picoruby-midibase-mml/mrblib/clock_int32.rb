# MIDIBASE::MML::InternalClock#wait_ticks on the mruby/c VM. Loaded after clock.rb (files load in
# name order), so this replaces that one. mruby/c's Integer is 32 bits: clock.rb's
# delta_ticks * 60_000_000 / (ppqn * tempo) overflows from 36 ticks on (an eighth note is 240) and
# every note went by at once. The same, in Float.
module MIDIBASE
  module MML
    class InternalClock
      def wait_ticks(delta_ticks, ppqn, tempo, player)
        remaining_us = (delta_ticks * 60_000_000.0 / (ppqn * tempo)).to_i
        while 0 < remaining_us && !player.stopped?
          while player.paused? && !player.stopped?
            sleep_ms WAIT_SLICE_MS
          end
          break if player.stopped?
          slice_us = WAIT_SLICE_MS * 1000
          slice_us = remaining_us if remaining_us < slice_us
          sleep_ms((slice_us + 999) / 1000)
          remaining_us -= slice_us
        end
        :ok
      end
    end
  end
end
