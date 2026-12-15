MRuby::Gem::Specification.new('picoruby-fm1-bsp') do |spec|
  spec.license = 'MIT'
  spec.author  = 'youchan'
  spec.summary = 'M-VAVE FM-1 board features (keys, LEDs, panel, jack ...) for PicoRuby, on felucca-bsp'
  spec.require_name = 'fm1'   # require "fm1" -> module FM1
  # src/ holds the VM bindings only; they call include/fm1_bsp.h's C contract. That contract is
  # implemented by ports/fm1/*.c, which the firmware build (port/femtoruby/build.sh) compiles with
  # felucca-bsp's include paths -- not here, so libmruby.a never sees felucca-bsp's headers.
end
