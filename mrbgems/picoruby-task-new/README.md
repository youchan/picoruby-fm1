# picoruby-task-new

mruby/c VM (FemtoRuby) 用の `Task.new(*args, name: nil) { |*args| ... }`。mruby/c 組み込みの `Task` には、
バイトコードから作る `Task.create` しかない (以前これを補っていた picoruby-task-ext は deprecated)。PicoRuby の
`PSG::Synth` や `MIDIBASE::MML::Player` は、ブロックを渡してタスクを作るので、これが必要になる。

```ruby
require "task-new"

q = Task::Queue.new
task = Task.new(q, name: "worker") { |queue| queue.push(:done) }
q.pop          # => :done
task.join
```

## 仕組み

mruby/c のタスクは、それぞれが独立した VM で、バイトコードから起動する。そこで、どのタスクも同じ小さなバイトコード
(`tools/task_boot.rb` を、ビルドのときに `mrbgem.rake` がそのビルドの mrbc で C の配列にしたもの) から起動する。
そのバイトコードが `Task.__take_job` で自分のぶんのブロックと引数を受け取り、ブロックを呼ぶ。

## 注意 (mruby VM の Task.new との違い)

ブロックは、作られた VM とは別の VM で、作ったメソッドが返ったあとに動く。なので、ブロックは作られた場所の
フレームから切り離してから渡す。その結果:

- **ブロックの外のローカル変数は使えない** (そのフレームはもうない)。必要なものは `Task.new` の引数で渡して、
  ブロックの引数で受け取る: `Task.new(self) { |player| player.run }`
- ブロックの中の `self` は、ブロックを書いた場所の `self` のまま (mruby VM の Task では main になる)
- mruby/c は、タスクが終わるとそのタスク (VM) が確保したメモリを解放する。タスクの中で作った文字列などを
  グローバル変数に入れて、タスクが終わったあとに読むと壊れている。結果を残すならシンボルや数値にするか、
  ほかのタスクが作ったオブジェクト (キューなど) に入れる

まだ起動していないタスクは 8 個まで (`TASK_NEW_MAX_PENDING`)。作られたタスクは次のスケジューリングで
ブロックを受け取るので、普通はすぐ空く。
