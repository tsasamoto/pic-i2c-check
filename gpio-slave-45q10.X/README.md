# GPIOスレーブ PIC18F45Q10

40ピンPDIPでは RC3/SCL が18番、RC4/SDA が23番。SCL／SDAは外部プルアップを使用する。VDDは11番と32番、VSSは12番と31番。~MCLRは1番。

内蔵HFINTOSC 64 MHz。未使用GPIOはデジタル入力と内部プルアップを設定する。コマンドと動作は [GPIOスレーブ](../GPIOスレーブ.md) を参照。

書き込み用HEXは dist/default/production に出力される。
