# The M-VAVE FM-1's own hardware: what isn't a generic GPIO/ADC/... gem's job.
#   require "fm1"
#   FM1.headphones?        # => true / false
#   FM1::Audio.start(256)  # the output; what it plays is registered in C by another gem
module FM1
  BOARD = "M-VAVE FM-1"
end
