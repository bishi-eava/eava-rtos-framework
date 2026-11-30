# eava RTOS Framework for ESP32

ESP32（ESP-IDF / FreeRTOS）向けの、小さなタスクフレームワークです。接頭辞は `erf_` です。

FreeRTOS にはタスク・キュー・タイマがそろっていますが、「タスクをどう分け、どう連絡させるか」は決まっていません。このフレームワークは、その書き方を 1 つにそろえます。

- 機能ごとに小さいタスクに分ける
- タスク間の連絡は、固定の形（12 バイト）のメッセージをキューで送る
- 4 バイトを超えるデータは、メモリを確保してポインタで送る（解放はフレームワークが行う）
- 自分のタスクへの仕事（タイマの満了など）もメッセージにして、届いた順に 1 つずつ処理する

利用者が書くのは「このコマンドが来たら何をするか」だけです。受信待ち、処理の振り分け、メモリの後片付けはフレームワークが行います。

## 主な機能

| 機能 | 内容 |
| --- | --- |
| メッセージ | 値（4 バイトまで）またはポインタを、あて先のタスク ID を指定して送る。割り込みからの送信用の関数もある |
| タスク | 状態遷移テーブル（状態 × コマンドの表）か、1 つの処理関数かを、タスクごとに選べる |
| タイマ | 時間が来ると、指定したコマンドが自分のタスクのキューへ届く |
| 返事 | 「返事はこのコマンドで」と書き添えて送ると、相手から返事のメッセージが届く |
| デバッグ | タスクごとの状態、スタックの残り、キューの使用数、送信失敗の回数、捨てたメッセージの数を一覧で出力する |

## 必要な環境

- ESP32 または ESP32-S3 のボード
- ESP-IDF（PlatformIO の `espressif32` プラットフォーム、または ESP-IDF 単体）

動作を確認した組み合わせは「動作確認」の節を見てください。

## サンプルを動かす

[PlatformIO](https://platformio.org/) を使います。

```sh
cd examples/minimal
pio run -e esp32dev -t upload --upload-port <ポート名>    # ESP32-DevKitC など
pio device monitor --port <ポート名>
```

M5Stack AtomS3R の場合は `-e atoms3r` を指定します。ボタンを押すたびに LED が 点灯 → 点滅 → 消灯 と切り替わり、ログが出ます。配線と操作のくわしい説明は、利用ガイドの 10 章にあります。

## 自分のプロジェクトで使う

1. プロジェクトのいちばん上の `CMakeLists.txt` に 1 行足します。

   ```cmake
   cmake_minimum_required(VERSION 3.16.0)
   list(APPEND EXTRA_COMPONENT_DIRS <このリポジトリの場所>/framework)
   include($ENV{IDF_PATH}/tools/cmake/project.cmake)
   project(my_project)
   ```

2. `examples/minimal/sdkconfig.defaults` を自分のプロジェクトへ写します（次の節）。
3. ソースで `#include "erf.h"` と書きます。

タスクの作り方は、利用ガイドの 9 章に手順があります。

## 前提とする設定（sdkconfig）

フレームワークは次の設定を前提にしています。ESP-IDF の既定値とは違うので、`sdkconfig.defaults` に書いてください。

| 設定 | 値 | ESP-IDF の既定 | 理由 |
| --- | --- | --- | --- |
| `CONFIG_FREERTOS_HZ` | 1000 | 100 | 1 tick = 1 ms にする。既定のままだと 10 ms 未満のタイマや待ちが 0 tick になる |
| `CONFIG_FREERTOS_TIMER_TASK_PRIORITY` | 20 | 1 | タイマの満了をアプリのタスクより先に処理する。**アプリのタスクの優先度は 20 未満にする** |
| `CONFIG_FREERTOS_TIMER_TASK_STACK_DEPTH` | 4096 | 2048 | タイマのコールバックからメッセージを送るため |
| `CONFIG_FREERTOS_TIMER_QUEUE_LENGTH` | 20 | 10 | タイマの開始・停止を短い間に多く呼んでも失敗しにくくする |
| `CONFIG_ESP_TASK_WDT_PANIC` | y | n | タスクが止まったまま動き続けないようにする |
| `CONFIG_FREERTOS_USE_TRACE_FACILITY` | y | n | CPU 使用率の出力に使う（使わなければ不要） |
| `CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS` | y | n | 同上 |

サンプルの `sdkconfig.defaults` には、このほか CPU 240 MHz、フラッシュ 80 MHz、ヒープ破壊検出を設定しています。これらはフレームワークの前提ではなく、製品ごとに決める項目です。

`sdkconfig.defaults` を変えたときは、生成済みの `sdkconfig.<環境名>` を消してからビルドし直してください。消さないと反映されません。

## 文書

ブラウザで読めます。

| 文書 | 内容 |
| --- | --- |
| [前編：はじめての FreeRTOS](https://bishi-eava.github.io/eava-rtos-framework/freertos_intro.html) | タスク、キュー、タイマ、割り込みなどの基礎 |
| [後編：概要と利用ガイド](https://bishi-eava.github.io/eava-rtos-framework/framework_guide.html) | フレームワークの考え方、使い方の手順、決まり、関数の一覧 |

元のファイルは `docs/` にあります。手元で読むときは、HTML ファイルをブラウザで開いてください。

関数ごとのくわしい仕様は、`framework/include` の各ヘッダファイルのコメントにあります。

## ディレクトリ構成

```
framework/            フレームワーク本体（ESP-IDF のコンポーネント）
  include/            公開ヘッダ（erf.h を読み込めば全部使える）
  src/                実装
  port/esp_idf/       ESP-IDF に依存する部分
docs/                 解説（HTML）
examples/
  minimal/            最小サンプル（ボタン・LED・ログの 3 タスク）
  selftest/           フレームワークの機能を順に試して合否を出す検証用プログラム
  isr_test/           割り込みからの送信の検証用プログラム（約 4 分）
```

`examples/minimal` は使い方の手本なので、わかりやすさを優先して小さくしてあります。網羅的な検証は `selftest` と `isr_test` で行っています。

## 動作確認

| 環境 | ESP-IDF | ボード | 確認した内容 |
| --- | --- | --- | --- |
| PlatformIO `espressif32@8.0.0` | 6.1.0 | ESP32 開発ボード（ESP32-D0WDQ6、フラッシュ 4 MB） | `selftest` 全 10 項目、`isr_test` 全 12 項目が合格。最小サンプルのボタン操作 |
| PlatformIO `espressif32@8.0.0` | 6.1.0 | M5Stack AtomS3R（ESP32-S3） | 同上 |

- `selftest` は 2026-11-27、`isr_test` は 2026-11-25 に実行した結果です。
- 開発の途中で、ESP-IDF 4.4.3（PlatformIO `espressif32@5.3.0`）と ESP-IDF 5.5.4（単体）でもビルドが通ることを確認しました。ただし現在のコードでは確認し直しておらず、どちらも実機では動かしていません。

割り込みからの送信の遅延（割り込みの中で送ってから、受け取るタスクの処理関数が動くまで）は、`portYIELD_FROM_ISR()` を呼んだ場合、同じコアで平均 13〜15 マイクロ秒でした。

## 検証していない条件

次の条件では動作を確かめていません。製品で使う場合は、その条件で確認してください。

- 最適化レベルの違い（確認したのは `-Og` のみ）
- Wi-Fi、Bluetooth、フラッシュ書き込み、省電力の動作中
- 多重割り込み（優先度の違う割り込みが重なる場合）
- IRAM に置いた割り込みハンドラからの送信（対応していません）

## 制限

- タスクの数は、タスク ID の一覧で事前に決めます（既定の上限は 32。`-DERF_TASK_MAX=n` で変更可）。実行中にタスクを増やしたり消したりすることはできません。
- 作ったタイマは消せません。
- 割り込みから送れるのは 4 バイトまでの値だけです（ポインタは送れません）。

## ライセンス

MIT License です。[LICENSE](LICENSE) を見てください。

Copyright (c) 2026 eava,LLC.
