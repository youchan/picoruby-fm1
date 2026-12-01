# picoruby-fm1

PicoRuby を M-VAVE FM-1 上で動かす試み。

## ハードウェア

- MCU: JieLi AC7911B (WL82 系)。デュアルコア 32bit `pi32v2` (ARM でも RISC-V でもない独自アーキ)、DC–320 MHz
- SiP 内蔵フラッシュ: 1MB SPI NOR (Puya P25Q80H)
- 基板上に JTAG/SWD/UART のデバッグパッドは露出していない
- ファームウェア更新は USB MIDI SysEx 経由。ブリック時は WL82 UBOOT1.00 (マスク ROM) で復旧可能

## 移植方針

ゼロから JieLi の生 SDK を叩くのではなく、[fm1-base](https://github.com/charlesvestal/fm1-base)
(土台: [felucca-bsp](https://github.com/hugelton/felucca-bsp)) の上に PicoRuby の HAL を実装する方針。
fm1-base が画面・パネル・LED・オーディオ・MIDI・ストレージなどのハードウェア抽象化と、
Linux ネイティブで動くビルドツールチェーン一式を既に提供しているため。

- `vendor/fm1-base` — felucca-bsp ベースのプラットフォーム層、ビルドツール (`tools/build.py` など)
- `vendor/picoruby` — PicoRuby 本体 (移植元)
- `vendor/fm1-emu` — [fm1-emu](https://github.com/joakimeriksson/fm1-emu)、FM-1 (pi32v2) のサイクルレベルエミュレーター。
  実機を持っていなくても `.fwsc` をそのまま動かして音を確認できる

いずれも git clone したものでリポジトリには含めない (`.gitignore`)。`scripts/setup-dev-env.sh` で再現する。

## 開発環境セットアップ

前提: Linux x86-64, git, curl, python3 (+ Pillow), Ruby (CRuby 3.4+, `mrbc` のビルドに必要)。
手元では確認済み: Ruby 4.0.2 (rbenv), Python 3.14.4 + Pillow 12.1.1。

```bash
./scripts/setup-dev-env.sh
```

これで以下が揃う:

1. `vendor/fm1-base` (felucca-bsp をサブモジュールとして含む) と `vendor/picoruby` の clone
2. `vendor/fm1-base/.toolchain/jieli` — JieLi の pi32v2 向け clang 4.0.1 ツールチェーン
   (`tools/setup_toolchain.sh` が SHA-256 検証つきでダウンロード、`$HOME` には何も置かない)
3. `vendor/fm1-base/.toolchain/ac79-sdk` — パッケージングに必要な AC79 SDK の 3 ファイル

### 動作確認 (smoke test)

fm1-base のテンプレートファームウェアがビルドできれば、ツールチェーンは正しく機能している:

```bash
cd vendor/fm1-base
JIELI_TOOLCHAIN=$PWD/.toolchain/jieli/toolchain AC79_SDK=$PWD/.toolchain/ac79-sdk \
    python3 tools/build.py template --no-ble
```

`template/build/template-usb.fwsc` が生成されれば OK。ここまでは確認済み。

## 実機なしで動作確認: エミュレーター

`vendor/fm1-emu` は実機の CPU (`pi32v2`) を命令レベルでエミュレートするので、JieLi ツールチェーンでビルドした
`.fwsc` をそのまま (再コンパイルせず) 実行できる。ビルドには Rust **nightly** が必要
(`fm1-core` クレートが unstable な `if let` guard を使っている。`setup-dev-env.sh` が
`rustup toolchain install nightly` して `cargo +nightly build` する)。

```bash
cd vendor/fm1-emu
cargo +nightly build --release -p fm1-emu
```

ヘッドレスでキー入力を再生して WAV に録音できる:

```bash
vendor/fm1-emu/target/release/fm1-emu --fwsc apps/keybeep/build/keybeep.fwsc \
    --keys '500-1200:n10' --ms 2000 --wav /tmp/out.wav
```

`--keys` の `nN` は鍵盤キー (N=0..26、n0 = F3)。`kN` はマトリクス ID 直指定で `k0..k13` はボタン
(ARP や PLAY など) なので、鍵盤を鳴らしたいときは `n` を使うこと (`k10` で試して ARP ボタンを押してしまい、
無音で首をかしげた実績あり)。`scripts/emu-smoke-test.sh` がこの一連の確認 (無音 → キーを押すと鳴る →
離すとフェードする) を自動でチェックする:

```bash
./scripts/emu-smoke-test.sh apps/keybeep/build/keybeep.fwsc
```

対話的に GUI で音を出して遊びたい場合は `fm1-live` (同リポジトリ、`cargo +nightly run --release -p fm1-live
-- --fwsc FILE.fwsc`) か、ブラウザ版 ([joakimeriksson.github.io/fm1-emu](https://joakimeriksson.github.io/fm1-emu/))
でローカルの `.fwsc` ファイルを開く方法がある (後者はビルド不要)。

### USB CDC コンソール (シリアル端末で `puts` を見る/打った文字を送る)

`fm1-emu` の `youchan/fm1-emu` フォーク (`usb-cdc` ブランチ、`vendor/fm1-emu` が submodule で
指しているコミット) は USB CDC-ACM (仮想シリアル) をホスト側に PTY として出す。双方向 (`puts`
の出力も、端末で打った文字の STDIN への入力も) 動く。`fm1-live --usb` 起動時に標準エラーに出る
パスを `screen`/`minicom` で開けばよい:

```bash
cd vendor/fm1-emu
cargo +nightly run --release -p fm1-live -- --usb --bin \
    ../../port/femtoruby/build/r2p2-femtoruby-fm1-emu.bin --entry 0x02000120
# => USB: CDC console on /dev/pts/N (connect with: screen /dev/pts/N, or minicom -D /dev/pts/N)
screen /dev/pts/N
```

`--fwsc` ではなく `--bin` + `-emu.bin` (`build.sh` が実機フラッシュ用の `r2p2-femtoruby-fm1.bin` と
並べて作る別ファイル): `--bin` は常にファイルの先頭バイトを XIP_BASE (`0x02000000`,
`fm1-soc/src/lib.rs`) にマップする一方、`r2p2-femtoruby-fm1.bin` の先頭バイトは `_start`
(`0x02000120`, felucca-bsp の実機 SPL ローダー規約どおり) なので、素の `r2p2-femtoruby-fm1.bin` を
そのまま `--bin` に渡すと全アドレスが 0x120 バイトずれる。ズレた先には意味のないバイト列が並んで
いて、たいてい数千命令以内に `Decode(UnknownInstruction ...)` で落ちる — ブート処理のどこにも
本当の原因はない。`-emu.bin` は先頭に 0x120 バイトの パディングを足しただけの、エミュレータ専用の
コピー (実機に焼く `r2p2-femtoruby-fm1.bin` 自体は変更なし)。

**先に `fm1-live` を起動してから `screen` で繋ぐと起動バナーを見逃す** (バナーは接続前にもう
送信済みで、`screen` が繋いだ時点のカーネル側 PTY バッファの中身次第になる — `screen` 自身が
attach 時に pending input を flush する実装だとまず見えない)。この対策として `fm1-live` に
**F5 でチップリセット**を割り当てている: `screen` で PTY に繋いだ**あとに** F5 を押すと、ファーム
ウェアが boot から再実行されてバナーがもう一度流れる。USB CDC の PTY 自体はリセットをまたいで
同じものが保たれる (`CdcPort` は実際のケーブル切断でしか PTY を作り直さない。チップリセット直後の
再エニュメレーション中は単に `cdc_connected()` が一瞬 false になるだけ) ので、繋ぎ直しは不要。

## 次のステップ

- `vendor/picoruby` の mrbc (バイトコードコンパイラ) をホストの CRuby でビルド
- fm1-base の `include/plat.h` 相当のプラットフォーム API に対する PicoRuby HAL を設計・実装
  (参考: `picoruby-esp32` が ESP32 向けにどう HAL を実装しているか)
- 実機への書き込み方法の確認 (`tools/fm1_install.py` 経由の USB MIDI SysEx 更新)
