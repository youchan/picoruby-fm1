# picoruby-midibase (mruby/c 版)

PicoRuby の [picoruby-midibase](https://github.com/picoruby/picoruby/tree/master/mrbgems/picoruby-midibase)
(MIDI のイベント、ルーター、クロック、ボイスの割り当て) を FemtoRuby (mruby/c VM) で使えるようにしたもの。
本家は Ruby だけでできているが、mruby VM 専用 (`add_conflict 'picoruby-mrubyc'`) になっている。Ruby は mruby/c でも
そのまま動くので、`mrblib/` は本家へのシンボリックリンク。足したのは `mrblib/_requires.rb` だけで、本家が使う
`Machine.uptime_us` のために `require "machine"` する (mruby/c では、gem は require するまでない)。

使い方は本家の README を参照。mruby/c の Integer は 32 bit なので、`Machine.uptime_us` (マイクロ秒) は
起動から約 36 分で負の値に一周する。時刻の差を使う処理は、その瞬間だけずれることがある。
