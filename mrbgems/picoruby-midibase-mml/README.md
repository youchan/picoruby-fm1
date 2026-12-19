# picoruby-midibase-mml (mruby/c 版)

PicoRuby の [picoruby-midibase-mml](https://github.com/picoruby/picoruby/tree/master/mrbgems/picoruby-midibase-mml)
(MML のシーケンサー) を FemtoRuby (mruby/c VM) で使えるようにしたもの。`mrblib/` は本家へのシンボリックリンクと、
mruby/c 用に一部のメソッドを上書きする 2 ファイル (ファイルは名前順に読まれるので、本家のあとに読まれる):

| ファイル | 上書きするもの |
| --- | --- |
| `player_task.rb` | `Player#start`: picoruby-task-new の `Task.new` で、プレイヤーを引数で渡してタスクを作る (ブロックの外のローカル変数は、そのタスクからは見えない) |
| `clock_int32.rb` | `InternalClock#wait_ticks`: 待ち時間を Float で計算する。mruby/c の Integer は 32 bit で、本家の `delta_ticks * 60_000_000` は 36 tick (8 分音符は 240) から桁あふれし、全部の音が一度に鳴っていた。もう 1 つ、待つ時間を `Machine.uptime_us` で測る。mruby/c の `sleep_ms(n)` は n + 1 ms 待つので、本家のように 10 ms ずつ足していくと 1 割遅れる (T150 の 8 分音符が 220 ms)。前の音の遅れは次の音から引く |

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

MML の書き方は本家の README_MML.md を参照。
