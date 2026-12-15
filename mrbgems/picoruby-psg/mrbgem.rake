# picoruby-psg on FemtoRuby (the mruby/c VM), with the FM-1's audio out as its output.
#
# PicoRuby's own picoruby-psg (vendor/picoruby/mrbgems/picoruby-psg) is for the mruby VM only
# (add_conflict 'picoruby-mrubyc'). This gem is its mruby/c edition, kept in this repository until
# both go upstream. It copies nothing it doesn't change:
#
#   - the sound engine (ports/common/psg.c) and include/psg.h are PicoRuby's, unchanged: the firmware
#     build (port/femtoruby/build.sh) compiles that psg.c, and the include path below points there;
#   - mrblib/driver.rb, prs.rb, synth.rb and midi_controller.rb are symlinks to PicoRuby's; sound.rb
#     is a copy with two mruby/c changes (see its head);
#   - new here: the mruby/c binding (src/mrubyc/psg.c), the board driver's Ruby side
#     (mrblib/driver_board.rb), PSG::Synth's mruby/c overrides (mrblib/synth_task.rb), and the FM-1
#     port (ports/fm1/psg_port.c, compiled by build.sh).
#
# PSG::Synth needs this repository's picoruby-midibase and picoruby-task-new (required at run time).
MRuby::Gem::Specification.new('picoruby-psg') do |spec|
  spec.license = 'MIT'
  spec.author  = 'HASUMI Hitoshi, youchan'
  spec.summary = 'Emulator of Programmable Sound Generator (PSG), on the mruby/c VM'

  upstream = "#{MRUBY_ROOT}/mrbgems/picoruby-psg"
  spec.cc.include_paths << "#{upstream}/include"
end
