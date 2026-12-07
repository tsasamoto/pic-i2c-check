# PIC18F25Q10 I²Cマスター試験

| MPLAB Xプロジェクト | 書き込み先 |
| --- | --- |
| `master-check.X` | 評価対象のPIC18F25Q10-I/SP |
| `gpio-slave.X` | 試験相手のPIC18F25Q10-I/SP |

両方をMPLAB Xで個別に開きます。ビルド設定はXC8 3.10とPIC18F-Q_DFP 1.31.492です。両側とも内蔵クロックは64 MHzです。

マスターはMSSP1を400 kHz（SSP1ADD = 39）に設定しています。High／Lowの割り込み優先度を有効にし、MSSP1の通信とバス衝突だけをHighにしています。Timer4はポーリングします。GPIOスレーブの7ビットアドレスは `0x2C` です。ACKや送信データを準備する間はSCLをLowに保持するため、実際のビット周期は長くなることがあります。

## I²Cの配線

ピン番号は両側ともPIC18F25Q10-I/SPの28ピンSPDIPです。

| 信号 | マスター側 | GPIOスレーブ側 |
| --- | --- | --- |
| SCL | RC3（14番） | RC3（14番） |
| SDA | RC4（15番） | RC4（15番） |
| GND | VSS | VSS |

SCL同士、SDA同士、GND同士を接続します。SCLとSDAはそれぞれ両PICに適合する共通のバス電圧へプルアップします。400 kHzのFast-modeでは、電圧の30%から70%までの立ち上がり時間が **300 ns以内**になるよう抵抗値を選びます。［[NXP I²C仕様書 §6・§7.1](https://www.nxp.com/docs/en/user-guide/UM10204.pdf)］

両プロジェクトのPICkit設定はターゲット給電が有効です。外部電源を使う場合は、MPLAB XでPICkitからの給電を無効にします。

## 実行

1. 試験相手に `gpio-slave.X` を書き込んで動作させます。異常を設定するコマンドは [GPIOスレーブの説明](GPIOスレーブ.md) を参照してください。
2. 評価対象で `master-check.X` のデバッグを開始します。`master_test.c` の `Master_Run()` 末尾の `masterDone = 1U;` にブレークポイントを設定します。その行に到達した時点で全試験のRAMログが確定しています。代入実行後は `masterDone == 1` です。
3. Watchesで `masterLog` を展開します。ログはRAMにあり、リセットで消えます。

## 自動実行する試験

16周実行し、データパターンを周ごと、試験項目ごとに変更します。

| 配列添字 | 試験 |
| --- | --- |
| 0 | 1バイトWrite・Read |
| 1 | 4バイトWrite・Read |
| 2 | 4バイトWrite後、Repeated STARTを使ってRead |
| 3 | WriteアドレスのNACK後にWrite・Read |
| 4 | ReadアドレスのNACK後にWrite・Read |
| 5 | 最初のデータバイトのNACK。先に旧データが保持されていることをReadで確認してから、別データをWrite・Read |
| 6 | SCLを約80 ms保持してタイムアウトさせ、解放後にWrite・Read。必要ならバス復旧後に再試行 |

全項目が成功したときは各項目の `passes == 16`、`failures == 0` です。NACK試験は、ドライバの分類値とSTOP完了を確認し、追加のバス復旧なしで次のWrite・Readとデータ照合に成功した場合を合格とします。タイムアウト試験は、SCLのLowが記録され、解放後の初回またはバス復旧後のWrite・Readでデータが一致した場合を合格とします。

## RAMログの読み方

- `masterLog[n].last` は最新の結果、`firstFailure` は最初の不合格の結果です。`firstFailure` は `failures > 0` の場合に有効です。
- `faultSnapshot` は異常を起こした転送での状態です。`rawError` はドライバのエラーコード、`txPhase` は送信段階（1がアドレス、2がデータ）です。`rawError` の正常な分類はアドレスNACKが `0x01`、データNACKが `0x02` です。
- `faultStop.requested` と `faultStop.completed` がともに1なら、NACKを受けた転送でSTOPを要求し、完了割り込みでPENが0、Pが1になったことを確認しています。`faultStop.lines = 0x18` はSCLとSDAがともにHighです。
- `initialWrite`、`initialRead` は復帰後に最初に試した転送結果です。初回で失敗した場合は `busClear`（0が失敗、1が成功）と `retryWrite`、`retryRead` を確認します。
- 転送結果の数値は `master_test.h` の `TransferResult` で確認できます。0は正常、4はタイムアウト、6は照合不一致、255は未実行です。不一致のときは `compareIndex`、`expectedByte`、`actualByte` で最初の差を確認できます。

## 流用元と試験用の変更

`i2c-host.X` のMCC生成コードをもとに、400 kHz設定、優先度別割り込み、送信段階によるNACK分類とSTOP完了待ちを組み込んでいます。明示的なバス復旧では、`main_pcbv2.X` 由来のTimer4とGPIOによるバス復旧処理を使います。MCCを再生成するときは `mssp1.c`、`i2c_host_event_types.h`、`interrupt.c` の試験用変更を保持してください。

## 実機試験の範囲

400 kHz設定で上記7項目を各16回実行し、112回合格・失敗0回でした。START直後の中断、バイトのビット途中での中断、SDA固着からのGPIOバス復旧、およびPICを評価対象のスレーブとして使う試験は別に行います。
