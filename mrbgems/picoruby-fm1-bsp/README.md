# picoruby-fm1-bsp

M-VAVE FM-1 固有のハードウェア (鍵盤、LED、液晶、ヘッドホンジャックなど) を PicoRuby から使うための mrbgem。
中身は [felucca-bsp](https://github.com/hugelton/felucca-bsp) の Ruby バインディングで、felucca-bsp 自体の
フォークやコピーではない (felucca-bsp のヘッダーは `vendor/felucca-bsp` のものを変更せずに include するだけ)。

GPIO / ADC / Watchdog のような汎用の API は、それぞれの picoruby gem の担当。この gem は FM-1 にしかないものだけを扱う。

```ruby
require "fm1"

FM1::BOARD        # => "M-VAVE FM-1"
FM1.headphones?   # => true (ヘッドホンが挿さっている) / false。生のピンの値で、チャタリング除去はしていない
FM1.master        # => 0..1023。MASTER つまみの位置 (大きいほど音が大きい)。読めなかったときは nil
```

## FM1::Audio: オーディオ出力

出力だけを担当するプリミティブ。**何を鳴らすかは、別の gem (シンセやサンプルプレイヤー) が C で登録する
レンダー関数**が決める。登録がなければ無音を出す。Ruby からは開始・停止と、時計の読み取りだけ。

```ruby
FM1::Audio.start(256)   # ブロック 256 フレーム (約 5.8 ms)。32..512 の偶数。省略時 256。失敗は RuntimeError
FM1::Audio.running?     # => true
FM1::Audio.block        # => 256 (止まっているときは 0)
FM1::Audio.rate         # => 44117.647 (24 MHz / 544。44100 ではない)
FM1::Audio.frames       # 出力したフレーム数の下位 31 bit (~13.5 時間で一周するので差で比べる)
FM1::Audio.underruns    # 間に合わなかった (かもしれない) ブロックの数
FM1::Audio.volume       # => 0..1023。今の音量
FM1::Audio.volume = 512 # 音量を固定する。nil で MASTER つまみに戻る
FM1::Audio.stop
```

### 音量 (MASTER つまみ)

出力の音量は、デフォルトで **MASTER つまみ**が決める。fm1-base と同じやり方で、つまみの値 (10 bit) をなめらかにして
(1 ブロックごとに残りの 1/8 ずつ近づく)、位置を 2 乗した値をゲインにする。ブロックの中では前のブロックのゲインから
1 フレームずつ近づけるので、つまみを回してもプチッとしない。`FM1::Audio.volume = n` で固定もできる。

ゲインはレンダー関数のあとに全ブロックにかかるので、レンダー関数はいつもフルスケールで書けばいい。オーディオが動いて
いるあいだは、オーディオ割り込みが ADC を持つ (1 ブロックに 1 回変換して、次のブロックで受け取る)。`FM1.master` は
そのときはその値を返し、止まっているときはその場で読む。felucca-bsp のキースキャン (`fm1_input.h`) を入れるときは、
スキャンも ADC を使うので、fm1-base のようにスキャンの読み取りを使うように変える必要がある。

### 音を作る gem から使う C の API (`include/fm1_bsp.h`)

```c
static void render(int32_t *dst, uint32_t frames, void *user)
{
    /* dst に frames 個のステレオフレーム (L, R 交互) を書く */
}

FM1_audio_set_render(render, &my_state);   /* NULL で無音に戻る。動作中でも切り替えられる */
```

- サンプルは **Q23 を `int32_t` に入れたもの** (-8388608..8388607、符号拡張、8 bit 左シフト *しない*。PCM16 なら ×256)。
  飽和処理はどこにもないので、書く前にクリップする
- レンダー関数は**オーディオ割り込みの中**で呼ばれる。VM の関数の呼び出し、メモリ確保、待ちは禁止。
  1 ブロックの時間内 (256 フレームなら約 5.8 ms) に終わらないと、DMA が古いブロックを繰り返す (アンダーラン)
- Ruby からレンダー関数へのパラメーターの受け渡し (ノートオンなど) は、その gem がロックなしのキューなどで行う
- `FM1_audio_frames()` は 64 bit のフレーム数 (サンプル単位の時計)

### アンダーランの検出

felucca-bsp 自体は何も数えないので、割り込みごとに 2 つの兆候を見ている。どちらも完全ではない
(felucca-bsp の docs/BOARD_IO.md)。

- 前のブロックからの間隔が 1.5 ブロック分を超えた
- レンダー中に DMA が書いている側の半分に入ってきた

### レンダー関数より長く割り込みを止めるもの

オーディオ割り込みの優先度は 3 で、`port/femtoruby/main.c` のタイマー割り込み (優先度 4) の処理中は待たされる。
タイマー割り込みに長い処理を入れると、その分だけアンダーランになる。USB の再接続 (`usb_retry` の中で 25 ms 待つ) は
このためにタイマー割り込みではなく、mruby/c のスケジューラーのサービス (`usb_retry_service`) から呼んでいる。

## FM1::LCD: 液晶 (240×240、RGB565)

フレームバッファは持たない (持つと 115,200 バイトで、VM のヒープ 192 KB の半分以上になる)。どのメソッドも、自分の
矩形だけを 480 バイトの行バッファ (felucca-bsp の `fm1_lcd.h` のもの) で 1 行ずつパネルに送る。描いた絵はパネル側の
メモリーに残るので、**最初に全体を 1 回描いて、あとは変わったところだけ描く**。

```ruby
L = FM1::LCD
L.clear                                   # 黒で塗る。L.clear(color) でほかの色
L.fill(0, 0, 240, 28, L.rgb(0, 80, 160))  # x, y, w, h, 色
L.text(8, 6, "PicoRuby FM1", L::WHITE, L.rgb(0, 80, 160))   # x, y, 文字列, 文字色, 背景色, 大きさ (省略時は白、黒、16)
L.image(150, 200, 4, 2, pixels)           # RGB565 (上位バイトが先) の String。w * h * 2 バイト
L.backlight = false
```

- 最初に描くときにパネルを初期化して黒で塗る (リセットの待ちで約 0.4 秒)
- 文字は等幅の ASCII (東雲フォント)。大きさは高さのピクセル数で、12 か 16 の倍数 (幅はその半分)。1 文字の升目を
  背景色ごと塗るので、上書きするときに消す必要はない。ASCII 以外は 1 バイトごとに `?` になる
- 画面からはみ出す矩形は切り取る。SPI のタイムアウトは `RuntimeError` で、次に描くときにパネルを初期化し直す
  (画面は消えるので、全体を描き直す)
- 描き終わるまで戻らない。割り込みは止めないので、オーディオは続く

### 変わるところだけ描く

数値や名前には `FM1::LCD::Label` を使う。表示中の文字列 (1 文字 1 バイト) を覚えていて、違う文字の範囲だけを送る。

```ruby
cutoff = L::Label.new(80, 40, 4, color: L::GREEN, bg: L::BLACK, size: 32)   # x, y, 文字数
cutoff.text = 127     # to_s して、文字数に合わせて切るか空白で埋める
cutoff.text = 128     # 最後の 1 文字だけ送る
cutoff.draw           # 全部描き直す (上に何かを描いたあと)
```

重ねて描いたものを消すときは、`clip` でその範囲に絞って、下の絵を描くコードをもう一度呼ぶ。範囲の外には何も送らない。

```ruby
L.fill(40, 10, 100, 60, L::RED)               # ポップアップ
L.clip(40, 10, 100, 60) { draw_background }   # 消す: その下だけ描き直す
```

描画のコードは `ports/fm1/lcd_draw.h` で、`tests/run.sh` が PC 上で偽のパネルを相手にテストする。

## 構成

| パス | 役割 |
| --- | --- |
| `include/fm1_bsp.h` | ポートの契約 (VM バインディングが呼ぶ C 関数) |
| `src/` | VM バインディング (`mrubyc/` が FemtoRuby 用)。picoruby の rake がビルドする。mruby VM 用 (`mruby/`) は PicoRuby (mruby VM) のポートを作るときに追加する |
| `ports/fm1/` | 契約の実機実装。felucca-bsp のヘッダーを include するのはここだけ。ファームウェアのビルド (`port/femtoruby/build.sh`) がコンパイルする |
| `mrblib/` | Ruby 側の定義 |

### felucca-bsp のヘッダーを `ports/fm1/` の 1 ファイルだけで include する理由

felucca-bsp のドライバーは状態をヘッダー内の `static` で持つ (`fm1_lcd.h` の行バッファ、`fm1_input.h` のスキャン状態など)。
2 つの翻訳単位が同じヘッダーを include すると、状態も 2 つに分かれて同期しない。なので、ドライバーを使うものは
`ports/fm1/fm1_bsp.c` に置いて、関数経由で公開する。タイマー割り込みから回す必要があるドライバー (キースキャンなど) は、
そこからフック関数を出して `port/femtoruby/main.c` の `fm1_timer5_irq` から呼ぶ。

## ビルドへの組み込み

`build_config/fm1-femtoruby.rb` (今は FemtoRuby のみ):

```ruby
conf.gem gemdir: File.expand_path("../../mrbgems/picoruby-fm1-bsp", MRUBY_ROOT)
```

## ライセンス

MIT。felucca-bsp (MPL-2.0) のファイルはこのリポジトリに含めていない。
