# 変更履歴と実機試験結果

## 2026-12-07

### 変更内容

- `master-check.X` に、START直後のSTOPとSTOPなしの解放、アドレス／データ途中での中断、SCL／SDA保持、バス衝突、途中のRead終了、データNACKなどの追加試験を組み込んだ。既存7項目と追加18項目を各16周実行する構成。
- START直後にSTOPを出した後、両線がHighでもMSSPが `S=1, P=0` のままなら、試験ケース[1]では最初のWrite前に自動復帰する。GPIOでSTOPを生成してMSSPを再初期化し、最初のWrite／Readとデータ照合の結果を `masterStressLog[1]` に記録する。
- `gpio-slave.X` に異常注入を追加した。コマンド `0xED` では、次のWriteの2番目のペイロードを受信した直後、ACKの第9クロックの前にSCLを約120 ms Lowに保持する。ACK済みの先頭1バイトは保持する。マスターはデータ送信中のタイムアウト、SCL解放後の復帰、保持データと復帰後のWrite／Readの結果を `masterStressLog[17]` に記録する。

### 実機試験結果

試験対象はPIC18F25Q10のMSSPマスター（400 kHz設定）、試験相手はPIC18F25Q10のGPIOスレーブ。各行はそれぞれの実機試験で取得したMPLAB XのRAMログの集計。

| RAMログ | 試験範囲 | 合格 | 失敗 |
| --- | --- | ---: | ---: |
| `watch-12071031.csv` | 従来7項目。正常Read／Write、Repeated START、アドレス／データNACK、SCLタイムアウト | 112 | 0 |
| `watch-12071055.csv` | 追加17項目、自動復帰導入前。失敗16回はすべてケース[1] | 256 | 16 |
| `watch-12071122.csv` | 追加17項目、ケース[1]の通信開始前の自動復帰を導入後 | 272 | 0 |
| `watch-12071149.csv` | 追加18項目、データACK直前のタイムアウト試験を追加後 | 288 | 0 |

- ケース[1]は自動復帰導入後に16回合格。16周目は `sspStat=0x08`、`lines=0x18`、`preStartRecovery=1`、`busClear=1`、`clearPulses=0`、`initialWrite=0`、`initialRead=0`。SCLとSDAがHighのままSTART状態が残った後、最初のWrite前に復帰し、読み戻しが一致した。
- ケース[17]は16回合格。16周目は `fault=0x04`、`timer4Flag=1`、`txPhase=2`、`txRemaining=2`、`lines=0x10`。SCL保持中の初回復帰は失敗し、解放後の2回目は成功した（`busClear=0`、`secondClear=1`）。保持データの確認と復帰後のWrite／Readも成功した（`check=0`、`retryWrite=0`、`retryRead=0`）。

製品版 `main_pcbv2.X` への反映と、MAIN基板を実際の接続先につないだ評価は今後実施する。

試験項目とRAMログの手順は [マスター異常試験](マスター異常試験.md)、試験相手の配線とコマンドは [GPIOスレーブ](GPIOスレーブ.md) を参照。
