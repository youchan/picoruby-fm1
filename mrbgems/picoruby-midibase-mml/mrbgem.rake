# picoruby-midibase-mml (the MML sequencer) on FemtoRuby (the mruby/c VM). PicoRuby's own
# (vendor/picoruby/mrbgems/picoruby-midibase-mml) is for the mruby VM only (add_conflict
# 'picoruby-mrubyc'). mrblib/ is symlinks to its Ruby, plus player_task.rb, which starts the
# player's task with picoruby-task-new's Task.new (mruby/c has none of its own).
# Kept in this repository until it goes upstream. require "midibase-mml".
MRuby::Gem::Specification.new('picoruby-midibase-mml') do |spec|
  spec.license = 'MIT'
  spec.author  = 'HASUMI Hitoshi, youchan'
  spec.summary = 'MIDI-oriented Music Macro Language sequencer, on the mruby/c VM'
end
