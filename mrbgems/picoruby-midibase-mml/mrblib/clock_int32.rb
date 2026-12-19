# MIDIBASE::MML::InternalClock#wait_ticks on the mruby/c VM. Loaded after clock.rb (files load in
# name order), so this replaces that one. Two changes from clock.rb:
#   - mruby/c's Integer is 32 bits: clock.rb's delta_ticks * 60_000_000 / (ppqn * tempo) overflows
#     from 36 ticks on (an eighth note is 240) and every note went by at once. Computed in Float.
#   - clock.rb adds up the slices it asked sleep_ms for. mruby/c's sleep_ms(n) wakes on the tick
#     after the n-th, n + 1 ms on a real FM-1 (20 x sleep_ms 10 = 220 ms), so every 10 ms slice
#     ran 10% long and T150 eighth notes took 220 ms. This waits until Machine.uptime_us says the
#     time has passed, and takes the last note's overshoot off the next one, so nothing piles up.
#     Differences of uptime_us stay right when the 32-bit value wraps (~36 min after boot).
require "machine"

module MIDIBASE
  module MML
    class InternalClock
      MAX_LATE_US = 50_000   # carry at most this much lateness to the next note

      def wait_ticks(delta_ticks, ppqn, tempo, player)
        target_us = (delta_ticks * 60_000_000.0 / (ppqn * tempo)).to_i - (@late_us || 0)
        start_us = Machine.uptime_us
        elapsed_us = 0
        while !player.stopped?
          if player.paused?
            paused_us = Machine.uptime_us
            while player.paused? && !player.stopped?
              sleep_ms WAIT_SLICE_MS
            end
            start_us += Machine.uptime_us - paused_us   # time spent paused doesn't count
          end
          break if player.stopped?
          elapsed_us = Machine.uptime_us - start_us
          remaining_us = target_us - elapsed_us
          break if remaining_us <= 0
          slice_ms = remaining_us / 1000
          slice_ms = WAIT_SLICE_MS if WAIT_SLICE_MS < slice_ms
          slice_ms = 1 if slice_ms < 1
          sleep_ms slice_ms
        end
        late_us = elapsed_us - target_us
        late_us = 0 if late_us < 0
        late_us = MAX_LATE_US if MAX_LATE_US < late_us
        @late_us = late_us
        :ok
      end
    end
  end
end
