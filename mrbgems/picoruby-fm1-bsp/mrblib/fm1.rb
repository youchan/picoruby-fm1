# The M-VAVE FM-1's own hardware: what isn't a generic GPIO/ADC/... gem's job.
#   require "fm1"
#   FM1.headphones?        # => true / false
#   FM1::Audio.start(256)  # the output; what it plays is registered in C by another gem
module FM1
  BOARD = "M-VAVE FM-1"
end

# The 240x240 panel, with no framebuffer: every call sends just its own rectangle to the panel, whose
# memory keeps the rest of the picture. So draw the screen once, then only what changes.
#   FM1::LCD.clear
#   FM1::LCD.text(8, 8, "CUTOFF")
#   cutoff = FM1::LCD::Label.new(80, 8, 4)
#   cutoff.text = 42           # sends only the characters that differ
# fill, text, image and backlight= are in C (src/mrubyc/fm1_bsp.c).
module FM1
  module LCD
    WIDTH  = 240
    HEIGHT = 240
    BLACK  = 0x0000
    WHITE  = 0xFFFF
    RED    = 0xF800
    GREEN  = 0x07E0
    BLUE   = 0x001F

    # 0..255 each -> RGB565
    def self.rgb(r, g, b)
      ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)
    end

    def self.clear(color = BLACK)
      fill(0, 0, WIDTH, HEIGHT, color)
    end

    # Draw only inside the rectangle while the block runs. To take away something that lay over other
    # things, run the same drawing code again with the clip on its rectangle. Nested clips narrow.
    def self.clip(x, y, w, h)
      old = __clip(x, y, w, h)
      begin
        yield
      ensure
        __clip_restore(old)
      end
      nil
    end

    # A text field of cols characters that keeps what it shows and sends only what differs from it
    class Label
      def initialize(x, y, cols, color: 0xFFFF, bg: 0, size: 16)
        @x = x
        @y = y
        @cols = cols
        @color = color
        @bg = bg
        @size = size
        @shown = " " * cols
        draw
      end

      # Anything with to_s; cut, or padded with spaces, to cols
      def text=(value)
        str = value.to_s
        len = str.bytesize
        first = nil
        last = 0
        i = 0
        while i < @cols
          c = i < len ? str.getbyte(i) : 32
          if c != @shown.getbyte(i)
            @shown.setbyte(i, c)
            first = i if first.nil?
            last = i
          end
          i += 1
        end
        return if first.nil?
        LCD.text(@x + first * (@size / 2), @y, @shown.byteslice(first, last - first + 1), @color, @bg, @size)
      end

      # All of it again: after something else was drawn over it, or inside LCD.clip
      def draw
        LCD.text(@x, @y, @shown, @color, @bg, @size)
      end
    end
  end
end
