# picoruby-psg (mruby/c 版、FM-1 出力)

PicoRuby の [picoruby-psg](https://github.com/picoruby/picoruby/tree/master/mrbgems/picoruby-psg)
(AY-3-8910 互換の PSG エミュレーター、3 音 + ノイズ + エンベロープ + LFO) を FemtoRuby (mruby/c VM) で動かし、
FM-1 のオーディオ出力 (`FM1::Audio`) で鳴らす gem。本家は mruby VM 専用 (`add_conflict 'picoruby-mrubyc'`) なので、
本体に入れてもらうまではこのリポジトリに置いている。

```ruby
require "psg"

d = PSG::Driver.new                         # FM-1 のオーディオ出力 (:board) を開始
d.set_timbre(0, PSG::Driver::TIMBRES[:triangle])
[60, 64, 67, 72].each do |note|             # ド ミ ソ ド
  d.voice_write(0, PSG.note_to_period(note), 0, 15, 1)   # voice, 周期, ノイズ周期, 音量 0..15, ミキサー (1: トーン)
  sleep_ms 250
end
d.voice_write(0, 0, 0, 0, 0)                # 音量 0 で止める
```

`PSG::Driver` (`send_reg` / `voice_write` / `set_timbre` / `set_pan` / `set_lfo` / `set_legato` / `mute`
とその `*_direct`、`play_prs`、`join`、`deinit`)、`PSG.note_to_period` / `PSG.set_tuning`、ドラムなどの
ボイスプログラム (`PSG.define_voice_program` ほか) に加えて、MIDI / MML で鳴らす `PSG::Synth` と
`PSG::MIDIController` も使える。使い方は本家の README を参照。

```ruby
require "psg"
require "midibase-mml"

synth  = PSG::Synth.new(PSG::Driver.new).start
router = MIDIBASE::Router.new
router.connect(:mml, synth, priority: 0)
seq    = MIDIBASE::MML::Sequence.new(["T150 L8 O5 c d e f g a b >c", "@0 T150 L4 O3 c e g >c"])
MIDIBASE::MML::Player.new(seq, output: router.output(:mml)).start.join
synth.stop.join
```

`PSG::Synth` は、このリポジトリの picoruby-midibase、picoruby-midibase-mml (MML のとき)、picoruby-task-new
(mruby/c 用の `Task.new`) を使う。

## 本家からコピーしたもの、変えたもの

| ファイル | 中身 |
| --- | --- |
| 音源エンジン (`ports/common/psg.c`)、`include/psg.h` | 本家のものを変更なしで使う。`port/femtoruby/build.sh` が本家のディレクトリからコンパイルし、`mrbgem.rake` が本家の `include/` を参照する |
| `mrblib/driver.rb`、`prs.rb` | 本家へのシンボリックリンク |
| `mrblib/sound.rb` | 本家のコピーに mruby/c 向けの変更を 2 つ: モジュールのインスタンス変数 (`@voice_programs` など) を定数に (mruby/c はモジュールの `@ivar` に代入すると `NotImplementedError`)、`Array#freeze` を呼ばない (mruby/c にない) |
| `mrblib/synth.rb`、`midi_controller.rb` | 本家へのシンボリックリンク |
| `mrblib/synth_task.rb` | `Synth#start` (picoruby-task-new の `Task.new` で、シンセを引数で渡してタスクを作る) と `current_time_us` (本家の `defined?(Machine)` は mrbc が `__defined_const?` の呼び出しにするが、mruby/c にはそれがなく、シンセのタスクが落ちていた) を上書き |
| `mrblib/driver_board.rb` | `PSG::Driver.new(:board)` (省略時も同じ): ボードのオーディオ出力を選ぶ。本家の `:pwm` / `:mcp4922` は RP2040 のピンを使うので、ここにはない |
| `src/mrubyc/psg.c` | mruby/c 用バインディング。本家の `src/mruby/psg.c` を 1 メソッドずつ移したもの。パケットのリングバッファは静的配列、キーワード引数は末尾の Hash で受ける |
| `ports/fm1/psg_port.c` | FM-1 のポート (下記) |

## FM-1 のポート (`ports/fm1/psg_port.c`)

本家の RP2040 ポートはコア 1、22.05 kHz のタイマー、1 ms のタイマーを使う。FM-1 では全部 fm1-bsp のレンダー関数
(オーディオ割り込み、優先度 3) の中で、1 ブロックずつやる。

- エンジンは `SAMPLE_RATE` 22050 で作られている。FM-1 は 24 MHz / 544 = 44117.647 Hz なので、出力 2 フレームに
  PSG 1 サンプル (22058.8 Hz、0.7 セント高い)
- 1 ms ごとの処理 (時刻付きパケット、LFO) は再生したフレーム数で数える (1 フレーム = 24 MHz の 544 カウント、1 ms = 24000)
- エンジンの出力は符号なし 12 bit (無音が 0)。DC ブロッカー (約 7 Hz のハイパス) を通して符号付き Q23 にするので、
  音の出始めと終わりにスピーカーが大きく動かない
- Ruby と割り込みはリングバッファと PSG の状態を共有する。コアは 1 つなので、Ruby 側は割り込みを止めるのがロック。
  割り込みの中ではロックしない (割り込み中に Ruby は動かない)
- `FM1::Audio.start` で先にブロックサイズを決めておけば、そのまま使う。まだなら 256 フレームで開始する。
  `deinit` は無音に戻すだけで、出力自体は止めない (`FM1::Audio.stop` で止まる)

fm1-emu で確認したこと: MML (上の例) のメロディーとベースが正しい音程とテンポで鳴る (8 分音符が約 0.2 秒)。
`PSG::MIDIController` はまだ試していない。三角波で C4/E4/G4/C5 が 250 ms ずつ、`send_reg` で入れた A4 の矩形波が 440.2 Hz で、
`mute` の時刻指定どおり 200 ms 後から 300 ms 鳴る。アンダーランなし。

実機 (2026-12-19) で確認したこと: MML の例のメロディーとベースが正しい音程で鳴る。T150 の例 (理論値 1600 ms) は
1803〜1808 ms かかっていた。mruby/c の `sleep_ms(n)` が n + 1 ms 待つためで、`clock_int32.rb` を
`Machine.uptime_us` で待つようにしてからは 1649〜1650 ms。アンダーランは 6 回とも 0。
