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

## 実機へのインストール

2026-12-16 に実機 (Linux から) で確認した。

- X0X (`FM-1_9010301`) から `fm1_install.py --classic` でインストールでき、再起動後に `FM-1_9900` を名乗る
- R2P2 シェル、`irb`、`require "fm1"`、`require "psg"` で PSG を鳴らす、MASTER つまみでの音量 (`FM1::Audio`) が動く
- このファーム自身からのインストール (`FELUCCA_OTA` の更新機能) で、新しいビルドに入れ替えられる

fm1-emu では、更新モードに入るところまで (`fm1-live --usb` に `fm1_install.py` で送ると、パッケージを確認して
ローダーを一時置き場に書き、USB から抜ける) を確認できる。ローダーの書き込みと再起動はエミュレーターが再現しない。

### 1. パッケージを作る

```bash
JIELI_TOOLCHAIN=$PWD/vendor/fm1-base/.toolchain/jieli/toolchain ./port/femtoruby/build.sh
JIELI_TOOLCHAIN=$PWD/vendor/fm1-base/.toolchain/jieli/toolchain python3 scripts/make-fwsc.py
```

`port/femtoruby/build/r2p2-femtoruby-fm1.fwsc` ができる。`scripts/make-fwsc.py` は fm1-base の
`tools/build.py` と同じやり方で、felucca-bsp の更新用ローダーを `FL_APP_END` 付きでビルドし、fm1-base の
`tools/fm1pkg_make.py --app-end` でパッケージにする。パッケージの名前 (identity) は `port/femtoruby/main.c` の
`FELUCCA_ID` (`FM-1_9900`)。インストーラーはインストール後に FM-1 がこの名前を名乗るかを確かめる。

ファーム (~800 KB) は通常のアプリ領域 `[0x4000, 0x93000)` (581,564 B) に入らないので、fm1-base の
「A bigger app slot」で領域を `[0x4000, 0xE0000)` (896,956 B) に広げている。**インストールするとこの領域全体を
書き換えるので、今のファームがそこに保存しているもの (純正ファームや Felucca 系のプリセット・プロジェクトなど)
は消える。** 先にバックアップしておくこと。0x4000 より下のブートローダーと 0xE0000 より上のデバイスのデータは
書き換えない。

### 2. インストールする

今 FM-1 に入っているファーム (純正、または Felucca や X0X など felucca-bsp ベースのもの) に、USB MIDI で送る。
送った先のファームが更新用ローダーを起動し、そのローダーがパッケージを書く。

```bash
python3 -m venv ~/fm1-venv && ~/fm1-venv/bin/pip install mido python-rtmidi
~/fm1-venv/bin/python vendor/fm1-base/tools/fm1_install.py --info                 # 今のファームの名前
~/fm1-venv/bin/python vendor/fm1-base/tools/fm1_install.py port/femtoruby/build/r2p2-femtoruby-fm1.fwsc --classic
```

**Linux では `--classic` を付ける。** 付けないと fast install (ローダーが 4 KiB ずつ読む) になり、2% で止まる。
4 KiB のデータを入れた SysEx (約 4.7 KB) が、python-rtmidi の ALSA シーケンサー経由では FM-1 に届かないらしい。
`--classic` は 512 B ずつ送り、ローダーは全体を 2 周読む (確認と書き込み)。それでもローダーの段階は 1 分ほど。

`fm1_install.py` はポート名や問い合わせで FM-1 を探す。ほかにも FM-1 らしいポート (エミュレーターの
`(emu)` など) があるときは `--port` で名前の一部を指定する (X0X なら `--port X0X`、このファームなら
`--port Felucca`)。felucca-bsp の `fm1_rescue.py` によると、UC25HQ80 フラッシュの個体で X0X 1.2.0 からは
ローダーが起動しなかった例がある (fm1-x0x#46)。

書き込みが終わると FM-1 が再起動し、`FM-1_9900` を名乗れば完了。途中で止まっても FM-1 は更新モード
(USB 名 `Felucca Update`) のまま待つので、インストーラーを止めて `--port "Felucca Update" --classic` で
やり直せば続きを書く。**電源は切らない。**

### 3. つなぐ

USB は MIDI (名前は `Felucca`) と CDC (仮想シリアル) の複合デバイスで、CDC に R2P2 シェルが出る。
デバイス名は環境による (Linux なら `/dev/ttyACM0` など)。

```bash
picocom /dev/ttyACM0      # 抜けるのは Ctrl+A → Ctrl+X (screen /dev/ttyACM0 でもいい)
```

端末を開く前の起動メッセージは、送信リング (2 KB) にたまっていて、端末を開くと (DTR が立ってから 100 ms 後に)
まとめて出てくる。2 KB を超えた分は捨てられ、切れたところに `[... output dropped: the console was not being read]`
と出る。プロンプト `$> ` が出ればシェルは動いている。
起動時に前回のクラッシュの記録 (`CRASH: ... pc=...`) があればそれも出るので、落ちたときの手がかりになる。

### 別のファームに入れ替える・元に戻す

このファームも felucca-bsp の更新機能 (`chip/ota.c`) を持つので、ほかのファームと同じように
`fm1_install.py` や Web インストーラーで別のパッケージ (X0X、Felucca、新しいビルドなど) を入れられる。
更新はシェルの裏 (mruby/c のスケジューラー) で受け付ける。

それもできないとき (起動しない、USB がつながらない) は、チップの更新モード (マスク ROM の UBOOT) から
felucca-bsp の `tools/fm1_rescue.py` で M-VAVE の純正ファーム (m-vave.com の PC Firmware、V15 と V16 の
`.fwsc`) を書き戻す。書く前にフラッシュ全体をバックアップし、今のフラッシュのヘッダーに合うバージョンを
選んでくれる (Linux でも動く)。

```bash
python3 -m venv ~/fm1-rescue && ~/fm1-rescue/bin/pip install pyusb libusb-package
sudo ~/fm1-rescue/bin/python vendor/felucca-bsp/tools/fm1_rescue.py V15.fwsc V16.fwsc           # 確認とバックアップだけ
sudo ~/fm1-rescue/bin/python vendor/felucca-bsp/tools/fm1_rescue.py V15.fwsc V16.fwsc --write   # 書き戻す
```

UBOOT に入る方法は 2 つ。

- USB MIDI で SysEx `F0 22 24 35 7D F7` を送る (このファームが動いていれば)。たとえば ALSA なら
  `amidi -l` でポートを調べて `amidi -p hw:N,0,0 -S 'F0 22 24 35 7D F7'`
- 起動に 2 回続けて失敗する (`port/femtoruby/main.c` の `fm1_cstart` の起動ガード)。起動して 2 秒動けば
  成功として数えるので、普通の再起動は数えない

## R2P2 シェル起動までの記録: 解決済み (2026-12-09)

`port/femtoruby/build.sh` は今、スモークテスト用の `boot.rb` ではなく本物の R2P2 シェル
(`vendor/picoruby/mrbgems/picoruby-r2p2/mrblib/main_task.rb`) をコンパイルしている
(`MAIN_TASK_RB` で `boot.rb` に戻せる)。`main.c` に `Watchdog_*`/`GPIO_*`/`IRQ_*`/
`picorb_random_bytes` を実装し、`build_config/fm1-femtoruby.rb` に `gpio`/`irq` ジェムを
追加して、リンクと起動自体はできるようになった。シェルの入力待ちループに入るまでに踏んだ
問題を記録しておく。

1. **ヒープ不足で `mrbc_alloc_out_of_memory()` → `mrbc_hal_abort()` が起きて無限ループで
   止まる。** `HEAP_SIZE` が 48 KB (`app.ld` の 96 KB RAM window) のままで、
   littlefs/vfs/shell/gpio/irq/watchdog を積んだ本物のシェルの起動時アロケーションを食い
   尽くしていた。症状は「USB enumeration が 5 秒で失敗する」という全く関係なさそうな形で
   出る (`fm1-live` 側の固定タイムアウト) — 原因は `FM1_IRQ_LOG=1` で `ie=false` が
   ずっと続いているのを見つけ、`FM1_TRACE=1` で命令トレースを取って、`cli` 実行命令の
   アドレスを `mrbc_hal_disable_irq` 以外も含めて全部 grep したら `mrbc_hal_abort` (
   `cli; goto self` で無限停止) にヒットし、その呼び出し元 `mrbc_alloc_out_of_memory` が
   `mrbc_hal_write(2, msg, 28)` で渡していた文字列アドレスを ELF の `.text` から直接
   読んで判明した ("Fatal error: Out of memory.")。`HEAP_SIZE` を 192 KB、`app.ld` の
   RAM window を 96 KB→256 KB に増やして解消。
2. **`Machine.set_hwclock(0)` が `false` を返すと `RuntimeError` で `main_task` が
   即死する。** `main_task.rb` はこれを `begin/rescue` の外で無条件に呼ぶので、
   `picoruby-machine` の mrubyc バインディング (`Machine_set_hwclock` が false を返すと
   `mrbc_raise`) に直撃する。`Machine_set_hwclock`/`get_hwclock` を `ms` (uptime) から
   のオフセットを持つ簡易ソフトウェアクロックとして実装し、常に成功を返すようにした。
3. **起動 ~1.2 秒ごとのリセットループ (以前「bus-invalid, `pc`=0, NULL 関数ポインタか」と
   していたもの)。** 本当の原因は newlib の syscall スタブの**名前**だった。JieLi の newlib
   (`libg.a`) は `_fstat_r` → `fstat`、`_write_r` → `write` のように reentrant ラッパーが
   *アンダースコアなし*の名前を呼ぶ構成で、しかも `libg.a` 自身がその名前のフォールバック
   (`sysfstat.o` など、中身は `_fstat_r` を呼び返すだけ) を持っている。`main.c` は
   `_fstat` などアンダースコア付きしか定義していなかった (誰も参照しないので
   `--gc-sections` で消えていた) ため、littlefs が未フォーマットの volume を見て出す
   `LFS_ERROR` の `printf` (`__smakebuf_r` → `_fstat_r`) で `fstat` ⇔ `_fstat_r` が無限に
   呼び合い、スタックが RAM を全部突き抜けて MMIO まで降りていった。積まれた戻りアドレスが
   `0x10008` の bit 3 を立てて**core 1 をゴミのエントリ (`fm1_fatal_stubs` の途中) から
   起動**させ、core 1 が即フォルト → core 1 側の `fm1_fault_c` → `fm1_reboot()` (PR_PWR
   リセット)。cpu0 の `fm1_fault_c` を狙った `FM1_TRACE_AT_PC` が当たらず、`fm1_crash` が
   全部 0 だったのはこのため。`fstat`/`write`/`read`/`close`/`lseek`/`sbrk`/`kill`/`getpid`/
   `gettimeofday` をアンダースコアなしの名前で `main.c` に定義して解消 (`gettimeofday` は
   `Time.now` 経由で同じ再帰に入っていた。`isatty` だけは `libg.a` 側が `_isatty` を呼ぶので
   そのまま)。リンク後にどのラッパーが何を呼ぶかは、`objdump -t` で `_*_r` を拾って
   `fm1-emu --list` で中の `call`/`goto` 先を見れば機械的に確認できる。
4. **littlefs の `No more free space` で `main_task` が終了する。** 3 を直すと
   `Shell.setup_root_volume` が実際に volume をフォーマット・マウントするようになり、
   8 KB (1 KB × 8 ブロック) の RAM ディスクが `setup_system_files` のディレクトリツリー
   (ディレクトリ 1 つにメタデータ 2 ブロック) で埋まった。64 KB でもまだ足りず、`/bin` に
   書き出される 35 個の実行ファイル (バイトコード計 ~34 KB、1 ファイル最低 1 ブロック) の
   あとの `/etc/init.d/r2p2` の書き込みで `No space left on device` になった。
   `LFS_RAM_BLOCK_COUNT` を 128 (128 KB) に、`app.ld` の RAM window を 256 KB→384 KB に
   増やして解消 (`_guard0` = `0x01C74000` の手前にまだ ~48 KB 残っている)。RAM ディスク
   なので電源を切れば消える — 本当の解決は実フラッシュのセクタ (`fm1_flash.h`) を使うこと。

**確認できていること:** `fm1-live --usb` の CDC コンソールで、volume のフォーマット →
ディレクトリ作成 → `/bin` への 35 個の書き出し → `/etc/init.d/r2p2` の読み込み
(`No app found`、アプリ未配置なので正常) → `Starting shell...` → `$> ` プロンプトまで通る。
`ls /bin`・`df`・`irb` (`puts 1 + 2` → `3`、`exit` でシェルに戻る) が動く。ヘッドレスの
`fm1-emu` でも 10 秒間リセットなし・core 1 の起動なし。**確認できていないこと:** 実機。

**未実装で目についたもの:** `Machine_get_unique_id` がスタブ (`false`) のままなので
`Machine.unique_id` が `nil` になり、`/etc/machine-id` の書き込みが
`Failed to save: /etc/machine-id (undefined local variable or method 'bytesize' for NilClass)`
で失敗する (起動は続く)。

**エミュレーターでの注意:** 起動中の `Press 's' to skip running /etc/init.d/r2p2` の
2 秒間に打った文字は skip 判定に食われる (`ls` の `s` でも skip になる)。プロンプトが
出てから打つこと。

**残っている疑問:** 3 の暴走で cpu0 のスタックは `_guard0` (`0x01C74000`) を下に越えて
いったはずなのに、`fm1_guard_enable(FM1_GUARD_STACK ...)` のスタックガードは発火しなかった
(`fm1_crash.emu=0`)。ガードの設定か、エミュレーターの模倣のどちらかが期待どおりに
なっていない。

## CDC コンソールの起動メッセージが化ける・繰り返される (2026-12-19)

実機で、起動後に端末 (`picocom` など) を開くと、起動メッセージが化けたり同じ行が繰り返されたりしていた。
fm1-emu に「端末があとから開く」状況を足して再現し、原因は 2 つあった。

1. **端末を開いた瞬間に送ったものが、tty のエコーで戻ってくる。** Linux の tty は開いた直後は ECHO が有効で、
   端末プログラムが raw モードに切り替える (`tcsetattr`) までの間に届いたものをそのまま送り返す。DTR が立つと
   すぐ、たまっていた起動ログ (最大 2 KB) を送っていたので、ちょうどその隙間に届き、シェルへの入力として戻って
   いた。シェルは起動ログの 1 行ずつをコマンドとして実行し (`Creating: command not found` …)、入力のエコーと
   プロンプトの描き直しで同じ行が何度も出ていた。
2. **誰もいない端末への問い合わせが、あとで答えられる。** シェルは起動時に `IO.wait_terminal` で `\e[5n`
   (DSR) を送って端末の有無を調べ、答えがなければ数秒でタイムアウトする。端末が開いていないとこの問い合わせも
   リングにたまり、端末を開いたときに端末エミュレーターが `\e[0n` と答える。それがプロンプトに入力として入り、
   最初のコマンドが `[0nls: command not found` になっていた。

`port/femtoruby/main.c` での対策:

- 送信リングへの書き込み位置 (`co_pend`) と、`ep3_tx()` が送る範囲 (`co_w`) を分けた。timer5 の割り込みの
  `cdc_settle()` が、DTR が立ってから `CDC_SETTLE_MS` (100 ms) 経ったところで `co_w` を進める。端末プログラムが
  raw モードにするまで送らない。DTR が落ちたら送るのを止め、残りは次に開いたときに送る
- ポートが閉じているあいだに書かれた `\e[5n` と `\e[6n` (カーソル位置の問い合わせ) は捨てる
- リングがいっぱいで捨てたところには、1 回だけ `[... output dropped: the console was not being read]` を入れる。
  そのためにリングの最後に場所を空けてある。これまでは `Failed to save: /etc/machine-id (undefi$> ` のように
  途中で切れて、化けたように見えていた

**エミュレーターでの再現:** `patches/fm1-emu-cdc-late-open.patch` を `vendor/fm1-emu` に当てると、`fm1-live` の
ヘッドレス (`--shot`) に次の環境変数が増える。fm1-emu のふつうの `--usb` は、構成が終わるとすぐ DTR を立てて
出力を読み続けるので、このままでは再現しない。

- `FM1_CDC_OPEN_MS=N`: N ms の時点で端末がポートを開く (それまで DTR を立てず、読まない)
- `FM1_CDC_ECHO_MS=N`: 開いてから N ms のあいだ、デバイスが送ったものを送り返す (tty の ECHO)
- `FM1_CDC_TYPE='MS:text;MS:text'`: 打ち込む文字 (`\r` で Enter、`\e` で ESC)
- `FM1_CDC_OUT=FILE`: コンソールの出力

```bash
(cd vendor/fm1-emu && git apply ../../patches/fm1-emu-cdc-late-open.patch && cargo +nightly build --release -p fm1-live)
FM1_NO_PLAY=1 FM1_CDC_OPEN_MS=9000 FM1_CDC_ECHO_MS=20 FM1_CDC_TYPE='10000:ls /bin\r' FM1_CDC_OUT=/tmp/cdc.txt \
    vendor/fm1-emu/target/release/fm1-live --bin port/femtoruby/build/r2p2-femtoruby-fm1-emu.bin \
    --entry 0x02000120 --usb --shot 12000
```

直す前のビルドでは、`/tmp/cdc.txt` が `command not found` の繰り返しになる。直したあとは、起動ログ (と捨てた
印) のあとにプロンプトが出て、`ls /bin` がそのまま動く。端末を最初から開いておく場合 (`FM1_CDC_OPEN_MS` なし)
の起動ログ、ロゴ、`ls`、`irb` も変わらず動くことを確かめた。ヘッドレスの `fm1-emu` でも 10 秒間リセットなし。
**確認できていないこと:** 実機。Linux 以外 (macOS など) の tty も開いた直後は ECHO が有効なはずだが、試していない。

**ついでに気づいたこと:** 端末がないとき、`Shell.new(clean: true)` の `IO.wait_terminal(timeout: 2)` が
エミュレーター上では 4 秒かかる (`sleep_ms 1` が 1 回 ~2 ms)。起動が 2 秒ほど余計に遅い。

## 次のステップ

- `vendor/picoruby` の mrbc (バイトコードコンパイラ) をホストの CRuby でビルド
- fm1-base の `include/plat.h` 相当のプラットフォーム API に対する PicoRuby HAL を設計・実装
  (参考: `picoruby-esp32` が ESP32 向けにどう HAL を実装しているか)
- 端末を開く前に送ったものを捨てる処理 (下の「CDC コンソールの起動メッセージが化ける・繰り返される」) を実機で確かめる
- `PSG::Synth` (MML / MIDI) を mruby/c で動かす (picoruby-midibase と `Task` API)
