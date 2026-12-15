# picoruby-psg on FemtoRuby (the mruby/c VM), with the FM-1's audio out as its output.
#
# PicoRuby's own picoruby-psg (vendor/picoruby/mrbgems/picoruby-psg) is for the mruby VM only
# (add_conflict 'picoruby-mrubyc'). This gem is its mruby/c edition, kept in this repository until
# both go upstream. It copies nothing it doesn't change:
#
#   - the sound engine (ports/common/psg.c) and include/psg.h are PicoRuby's, unchanged: the firmware
#     build (port/femtoruby/build.sh) compiles that psg.c, and the include path below points there;
#   - mrblib/driver.rb, prs.rb and sound.rb are symlinks to PicoRuby's;
#   - new here: the mruby/c binding (src/mrubyc/psg.c), the board driver's Ruby side
#     (mrblib/driver_board.rb), and the FM-1 port (ports/fm1/psg_port.c, compiled by build.sh).
#
# Left out: PSG::Synth and PSG::MIDIController (PicoRuby's mrblib/synth.rb, midi_controller.rb), which
# need picoruby-midibase and the mruby VM's Task API. PSG::Driver is the whole API here.
MRuby::Gem::Specification.new('picoruby-psg') do |spec|
  spec.license = 'MIT'
  spec.author  = 'HASUMI Hitoshi, youchan'
  spec.summary = 'Emulator of Programmable Sound Generator (PSG), on the mruby/c VM'

  upstream = "#{MRUBY_ROOT}/mrbgems/picoruby-psg"
  spec.cc.include_paths << "#{upstream}/include"
end
