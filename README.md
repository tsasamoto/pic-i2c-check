# PIC18F25Q10 I²Cマスター試験

| MPLAB Xプロジェクト | 書き込み先 |
| --- | --- |
| `master-check.X` | 評価対象のPIC18F25Q10-I/SP |
| `gpio-slave.X` | 試験相手のPIC18F25Q10-I/SP |

両方をMPLAB Xで個別に開きます。ビルド設定はXC8 3.10とPIC18F-Q_DFP 1.31.492です。両側とも内蔵クロックは64 MHzです。マスターはMSSP1で100 kHz（SSP1ADD = 159）、スレーブはGPIOで応答します。スレーブの7ビットアドレスは `0x2C` です。

## I²Cの配線

ピン番号は両側ともPIC18F25Q10-I/SPの28ピンSPDIPです。

| 信号 | マスター側 | GPIOスレーブ側 |
| --- | --- | --- |
| SCL | RC3（14番） | RC3（14番） |
| SDA | RC4（15番） | RC4（15番） |
| GND | VSS | VSS |

SCL同士、SDA同士、GND同士を接続します。短い配線でPIC 2台をつなぐ場合は、SCLとSDAをそれぞれ **6.2 kΩ** で両PICに適合する共通のバス電圧へプルアップするところから始めます。基板上に既存のプルアップがある場合は、それを使えます。100 kHzでは立ち上がり時間を電圧の30%から70%の間で測り、1 µs以内か確認します。［[NXP I²C仕様書 §6・§7.1](https://www.nxp.com/docs/en/user-guide/UM10204.pdf)］

## 実行

1. 試験相手に `gpio-slave.X` を書き込んで動作させます。異常を設定するコマンドは [GPIOスレーブの説明](GPIOスレーブ.md) を参照してください。
2. 評価対象で `master-check.X` のデバッグを開始します。`master_test.c` の `Master_Run()` 末尾の `NOP()` にブレークポイントを設定して実行します。完了時は `masterDone == 1` です。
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

全項目が成功したときは各項目の `passes == 16`、`failures == 0` です。NACK試験は、復旧処理を追加せずに復帰できた場合を合格とします。タイムアウト試験は、SCLのLowが記録され、解放後の初回またはバス復旧後のWrite・Readでデータが一致した場合を合格とします。

## RAMログの読み方

- `masterLog[n].last` は最新の結果、`firstFailure` は最初の不合格の結果です。`firstFailure` は `failures > 0` の場合に有効です。
- `faultSnapshot` は異常を起こした転送での状態です。`rawError` はMCCのエラーコード、`txPhase` はソフトが送信した段階（1がアドレス、2がデータ）です。NACK試験の判定には送信段階を用い、ドライバの分類も確認できるよう両方を残します。
- `initialWrite`、`initialRead` は復帰後に最初に試した転送結果です。初回で失敗した場合は `busClear`（0が失敗、1が成功）と `retryWrite`、`retryRead` を確認します。
- 転送結果の数値は `master_test.h` の `TransferResult` で確認できます。0は正常、4はタイムアウト、6は照合不一致、255は未実行です。不一致のときは `compareIndex`、`expectedByte`、`actualByte` で最初の差を確認できます。

## 流用元と試験用の変更

`i2c-host.X` のMCCの100 kHz設定、ピン設定、初期化と割り込みを流用しています。`main_pcbv2.X` からTimer4、`i2c.c` のバス待ち・復旧処理、アドレスNACK時のMSSPリセット処理を取り込み、NACK／衝突の状態記録を追加しました。バス待ちはSTOPなどの周辺回路の動作完了も待ちます。GPIOで復旧STOPを出す前にはSCLをLowにしてからSDAをLowにします。

この版の動作確認はXC8ビルドまでです。GPIOスレーブのSCL延長、STOPの成立、NACKとタイムアウト後の実機復帰はバス波形とRAMログで確認してください。
