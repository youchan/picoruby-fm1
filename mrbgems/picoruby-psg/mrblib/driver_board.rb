# PSG::Driver.new for the mruby/c edition: the board's own audio out (on the FM-1, its I2S codec
# through FM1::Audio), which the port provides (psg_drv_board). PicoRuby's :pwm and :mcp4922 drive
# RP2040 pins and are not here. Loaded after driver.rb (the files load in name order), so this
# initialize replaces that one; the rest of driver.rb (join, play_prs, invoke) stays.
module PSG
  class Driver
    def initialize(type = :board, **opt)
      case type
      when :board, :fm1
        Driver.select_board
      else
        raise ArgumentError, "Unsupported driver type: #{type} (this board has :board)"
      end
    end
  end
end
