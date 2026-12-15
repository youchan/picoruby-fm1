# picoruby-fm1-bsp

M-VAVE FM-1 固有のハードウェア (鍵盤、LED、液晶、ヘッドホンジャックなど) を PicoRuby から使うための mrbgem。
中身は [felucca-bsp](https://github.com/hugelton/felucca-bsp) の Ruby バインディングで、felucca-bsp 自体の
フォークやコピーではない (felucca-bsp のヘッダーは `vendor/felucca-bsp` のものを変更せずに include するだけ)。

GPIO / ADC / Watchdog のような汎用の API は、それぞれの picoruby gem の担当。この gem は FM-1 にしかないものだけを扱う。

```ruby
require "fm1"

FM1::BOARD        # => "M-VAVE FM-1"
FM1.headphones?   # => true (ヘッドホンが挿さっている) / false。生のピンの値で、チャタリング除去はしていない
```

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
