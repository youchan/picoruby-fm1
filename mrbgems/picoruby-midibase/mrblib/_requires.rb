# Loaded first (files load in name order). PicoRuby's midibase reads Machine.uptime_us, which the
# mruby VM always has (picoruby-machine is a dependency); under mruby/c a gem is there only once
# required.
require "machine"
