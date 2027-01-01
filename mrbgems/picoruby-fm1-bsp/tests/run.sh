#!/bin/sh
# FM1::LCD's drawing code on this PC, with a fake panel (needs vendor/picoruby for the fonts, ruby, cc)
set -eu
GEM="$(cd "$(dirname "$0")/.." && pwd)"
SHINONOME="$GEM/../../vendor/picoruby/mrbgems/picoruby-shinonome"
OUT=$(mktemp -d); trap 'rm -rf "$OUT"' EXIT
ruby -r "$SHINONOME/utils/font_convert.rb" -e '
  bdf, out = ARGV
  FontConvert.make(name: "12", w: 6, h: 12, type: :ascii, src: "#{bdf}/shnm6x12a.bdf", dst: "#{out}/ascii_12_table.h")
  FontConvert.make(name: "16", w: 8, h: 16, type: :ascii, src: "#{bdf}/shnm8x16a.bdf", dst: "#{out}/ascii_16_table.h")
' "$SHINONOME/lib/shinonome-0.9.11/bdf" "$OUT"
${CC:-cc} -std=c11 -Wall -Wextra -Werror -O1 -fsanitize=address,undefined -fno-sanitize-recover=all \
  -I"$GEM/include" -I"$GEM/ports/fm1" -I"$OUT" "$GEM/tests/lcd_draw_test.c" -o "$OUT/test"
"$OUT/test"
