# picoruby-midibase (MIDI events, routing, clock, voice allocation) on FemtoRuby (the mruby/c VM).
# PicoRuby's own (vendor/picoruby/mrbgems/picoruby-midibase) is pure Ruby but declared for the mruby
# VM only (add_conflict 'picoruby-mrubyc'); its Ruby runs on mruby/c unchanged, so mrblib/ is
# symlinks to it. Kept in this repository until it goes upstream. require "midibase".
MRuby::Gem::Specification.new('picoruby-midibase') do |spec|
  spec.license = 'MIT'
  spec.author  = 'HASUMI Hitoshi'
  spec.summary = 'Common MIDI 1.0 parser, encoder, clock, and voice allocator, on the mruby/c VM'
end
