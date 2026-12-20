# KUMITATE-C3 × REYAX RYUW122 UWB 測距実験

合同会社タテプロ / クミタテ

## 概要

KUMITATE-C3（ESP32-C3）とREYAX RYUW122_LiteをUARTで接続し、UWB（Ultra Wideband）による2台間の距離測定を行う実験用プログラムです。

同一のArduinoソースコードでANCHORとTAGを切り替え、ANCHOR側のOLEDに測定距離、RSSI、測距成功率、測距応答時間を表示します。

本プロジェクトでは、UWBモジュールの使い方の確認と、測距精度・通信距離・応答性能の評価を目的としています。

## 実験構成

```text
KUMITATE-C3                 KUMITATE-C3
    UART                        UART
      |                           |
RYUW122_Lite  <-- UWB通信 -->  RYUW122_Lite
   ANCHOR                         TAG
      |
   OLED表示
```

- ANCHOR：測距要求を送信し、測定距離を取得する側
- TAG：ANCHORからの測距要求に応答する側
- 距離計算はRYUW122内部で行い、ESP32-C3は設定、受信データ解析、表示を担当する。

## 使用機材

- KUMITATE-C3 × 2台
- REYAX RYUW122_Lite × 2台
- ジャンパ線
- USB Type-Cケーブル、またはモバイルバッテリー
- Arduino IDE（Arduino-ESP32環境）

## ハードウェア接続

![配線図](./KUMITATE-C3_RYUW122_wiring.png)

| RYUW122_Lite端子 | KUMITATE-C3端子 | 内容 |
| --- | --- | --- |
| 1: VDD | 3.3V | 電源 |
| 2: NRST | IO6 | ハードウェアリセット |
| 3: RXD | IO5（TX） | ESP32-C3 → RYUW122 |
| 4: TXD | IO4（RX） | RYUW122 → ESP32-C3 |
| 5: PA7 | 未接続 | 動作モード表示 |
| 6: GND | GND | 共通GND |

**注意：** RXDとTXDは交差接続する。RYUW122の電源には3.3Vを使用し、5Vを直接入力しないこと。電源容量も確認すること。

### UART設定

| 項目 | 設定 |
| --- | --- |
| UART | Serial1 |
| ボーレート | 115200bps |
| データ長 | 8bit |
| パリティ | なし |
| ストップビット | 1bit |
| ATコマンド終端 | CR + LF（\r\n） |

### OLED設定

KUMITATE-C3搭載OLEDを使用する。

| 項目 | 設定 |
| --- | --- |
| コントローラ | SSD1306 |
| 解像度 | 128 × 64 |
| I2Cアドレス | 0x3C |
| SDA | IO1 |
| SCL | IO2 |

## Arduino IDEの準備

1. ESP32ボードパッケージ（Arduino-ESP32）をインストールする。
2. KUMITATE-C3に対応するESP32-C3ボード設定を選択する。
3. ライブラリマネージャから以下をインストールする。
   - Adafruit GFX Library
   - Adafruit SSD1306
4. USB CDC On Bootを有効にする。
5. シリアルモニタを115200bpsに設定する。手動でATコマンドを送る場合は改行設定をCR + LFにする。

## ソースコードの設定

### 動作モード

ANCHOR側とTAG側で同じソースコードを使用する。`UWB_MODE` のみ切り替える。

```cpp
#define MODE_TAG    0
#define MODE_ANCHOR 1

#define UWB_MODE MODE_ANCHOR
// #define UWB_MODE MODE_TAG
```

TAG側に書き込む場合は `UWB_MODE` を `MODE_TAG` に変更する。

### GPIO設定

```cpp
#define UWB_RX  4
#define UWB_TX  5
#define UWB_RST 6
```

### UWB設定

```cpp
#define NETWORK_ID     "KUMITATE"
#define ANCHOR_ADDRESS "ANCHOR01"
#define TAG_ADDRESS    "TAG00001"
#define NETWORK_KEY    "00000000000000000000000000000000"

#define DISTANCE_CAL_CM 0

#define ANCHOR_PAYLOAD "P"
#define TAG_PAYLOAD    "R"

#define MEASURE_INTERVAL 1000
#define RANGING_TIMEOUT  2000
#define NO_SIGNAL_COUNT  3
```

- NETWORK_IDとNETWORK_KEYは両モジュールで共通にする。
- ADDRESSはモジュールごとに異なる値にする。
- 全ゼロの暗号化キーは評価用。実製品では適切な鍵管理を行う。
- 補正値の例は0cm（補正なし）。実測後に必要な値を設定する。
- 測距周期の単位はms。通常は1秒周期とする。
- 測距要求データ・応答データの長さは文字列から自動計算する。

## ATコマンドの設定

![ATコマンドの流れ](./KUMITATE-C3_RYUW122_AT_flow.png)

### 共通設定

| ATコマンド | 内容 |
| --- | --- |
| `AT` | UART通信確認 |
| `AT+MODE=0` / `AT+MODE=1` | TAG / ANCHORモード設定 |
| `AT+CHANNEL=9` | UWBチャネル9（中心周波数7987.2MHz） |
| `AT+BANDWIDTH=0` | 無線データレート850kbps |
| `AT+NETWORKID=KUMITATE` | ネットワークID設定 |
| `AT+CPIN=...` | AES128用の共通ネットワークキー設定 |
| `AT+ADDRESS=...` | モジュールの個別アドレス設定 |

国内での使用を想定してチャネル9を指定する。屋外での使用前には、使用するモジュールの技適表示および認証条件を確認すること。

### ANCHOR専用設定

| ATコマンド | 内容 |
| --- | --- |
| `AT+ADDRESS=ANCHOR01` | ANCHORのアドレス設定 |
| `AT+CAL=0` | 距離オフセット補正（-100～+100cm） |
| `AT+RSSI=1` | RSSI出力を有効化 |
| `AT+ANCHOR_SEND=TAG00001,1,P` | TAGへのデータ送信および測距要求 |

### TAG専用設定

| ATコマンド | 内容 |
| --- | --- |
| `AT+ADDRESS=TAG00001` | TAGのアドレス設定 |
| `AT+TAGD=0,0` | TAGのRFを常時有効にする |
| `AT+TAG_SEND=1,R` | ANCHORへ返すデータを登録する |

TAGの登録データが返されず、応答データ長が0になることが実験中に観測された。ペイロード長の差による測距失敗の可能性を考慮し、PING/PONGの4バイトからP/Rの1バイトに変更している。両条件の性能比較は今後実施する。

## プログラムの動作

### 起動時

1. USBシリアル通信とUART1を初期化する。
2. OLEDを初期化する。
3. NRST端子を200ms間LowにしてRYUW122をリセットする。
4. NRSTをHighに戻し、1200ms待機する。
5. 起動時のUART受信データを破棄する。
6. ATコマンドでUWBの動作条件を設定する。
7. 初期化成功時はANCHOR側にWAIT...、TAG側にREADYを表示する。

初期設定のATコマンドは正常応答を確認してから次のコマンドへ進む。また、設定コマンド送信前に1秒間の待ち時間を設ける。

### 測距処理

1. ANCHORが設定周期で測距要求を送信する。
2. TAGが応答し、RYUW122が距離を測定する。
3. ANCHOR側が `+ANCHOR_RCV` を受信して距離、RSSIを解析する。
4. 有効な測距結果が返った場合のみ成功回数を加算する。
5. 測距成功率と応答時間を計算し、OLEDを更新する。
6. 測距結果がタイムアウトした場合は失敗をカウントする。
7. 3回連続で測距失敗した場合はNO SIGNALを表示する。測距成功後は通常表示に復帰する。

`+OK` はコマンドが受け付けられたことを示し、測距成功そのものではない。

## OLED表示

ANCHOR側の表示例：

```text
UWB ANCHOR          95%
---------------------
DISTANCE

     125cm

RSSI: 68        60.2ms
```

| 表示内容 | 説明 |
| --- | --- |
| UWB ANCHOR | 動作モード |
| 95% | 電源投入後の累積測距成功率 |
| 125cm | 補正後の測定距離 100cm未満は従来どおりcm単位の整数で表示し、100cm以上はm単位で小数点以下2桁まで表示する。 |
| RSSI | 受信信号強度の報告値 |
| 60.2ms | ATコマンド送信直前から有効な測距結果受信までの応答時間 |
| NO DATA | 一時的な測距失敗 |
| NO SIGNAL | 3回連続で測距失敗した状態 |
| ERROR | 初期化失敗 |
| READY | TAG側で初期化が完了した状態 |

表示値は説明用の例であり、同時に測定した実測値ではない。RSSIは符号や単位の解釈を断定せず、モジュールの報告値をそのまま表示する。

### 測距成功率

```text
測距成功率(%) = 測距成功回数 / 測距要求回数 × 100
```

累積値は電源投入時にリセットされる。距離の正確さを示す値ではない。

### 測距応答時間

`micros()` を用いて、ATコマンド送信直前から有効な距離測定結果を受信するまでの時間を計測する。

UART転送やESP32側の受信処理時間を含む。メーカー公称の応答時間と完全に同じ測定条件ではない。

### 距離補正（AT+CAL）

実測値と基準距離の差を補正値として設定する。

例：実距離100cmに対して平均測定値108cmの場合、`DISTANCE_CAL_CM` を-8に変更する。

```cpp
#define DISTANCE_CAL_CM -8
```

補正値はモジュール内のフラッシュに保存される。本コードでは起動時に指定値を設定する。一定のオフセットを補正する機能であり、測定値のばらつきを低減する機能ではない。

## シリアルログ例

```text
TX: AT+ANCHOR_SEND=TAG00001,1,P
RX: +OK
RX: +ANCHOR_RCV=TAG00001,0,,125 cm,68
Distance: 125 cm
RSSI: 68
Response Time: 60.2 ms
Success: 95/100 (95%)
```

## 実験で確認した注意点

### TX/RXの接続

誤配線によりATコマンドが応答しなかった。UARTループバック試験によってESP32側の動作を確認した後、RXD・TXDを正しく交差接続して解消した。

### ATコマンド間の待ち時間

連続設定中にAT+CHANNELで応答タイムアウトが発生した。設定コマンド送信前に1秒間の待ち時間を追加することで、初期設定が通過することを確認した。

### USB CDCによる処理遅延

シリアルモニタが接続されていない側で更新周期が遅くなり、接続先をANCHORに切り替えた際に改善した。USB CDCのログ送信待ちが原因である可能性が高い。

USB CDCを使用するArduino-ESP32環境では、以下の設定によりログ送信待ちによる遅延を抑制する。

```cpp
Serial.begin(115200);
Serial.setTxTimeoutMs(0);
```

送信できなかったログが欠落する場合がある。使用するArduino-ESP32のバージョンで動作確認すること。

## 実測結果（2026-12-20時点）

- UARTループバック、AT応答、ANCHOR/TAG間の測距が確認できた。
- OLED表示、RSSI取得および応答時間の表示を追加した。
- システム全体の測距応答時間はおおむね60msだった。
- 静止状態の測距データ例：
  - 37、34、41、22、33、34cm（平均33.5cm、最大最小差19cm）
  - 52、56、50、48、53cm（平均51.8cm、最大最小差8cm）
- 約50cmの距離でRSSI報告値60程度を観測した。
- これらは試作時の観測値であり、厳密な測距精度や最大測距距離の評価結果ではない。基準距離、アンテナの向き、周囲の物体、測定条件を揃えて評価する必要がある。

## 今後の実験

| 実験項目 | 評価内容 |
| --- | --- |
| 近距離測距 | 基準距離と測定値の誤差 |
| キャリブレーション | 補正前後の測距誤差 |
| 測距周期 | 1000ms、500ms、200ms、100ms等での成功率・応答時間 |
| ペイロード比較 | 4バイトと1バイトでの測距成功率・応答時間・ばらつき |
| 屋外最大測距距離 | 10m、20m、50m、75m、100mでの測距成功率・RSSI |
| 障害物 | 壁、木材、金属、人体などの影響 |
| アンテナ配置 | アンテナの向き・高さによる違い |
| 通信途絶 | TAG電源断および復帰時のOLED表示 |

屋外測定では、公称の100mを目標にする。測量用巻尺、既知の距離の走路、ウォーキングメジャーなどを用いて基準距離を設定する。アンテナ間距離の確認、反射物の影響、測定高さの統一にも注意する。

## 今後の機能追加候補（未実装）

- CSV形式での測定ログ出力・保存
- LittleFS等によるPC非接続時のデータ記録
- 平均値、最大値、最小値、標準偏差の計算
- 移動平均フィルタによる表示安定化
- ボタンによる測距周期設定、成功率リセット
- 複数ANCHORによる位置推定

## 参考資料

- [REYAX RYUW122_Lite 製品ページ](https://reyax.com/product/UWB/RYUW122_Lite)
- [RYUW122_Lite データシート](https://reyax.com/upload/products_download/download_file/RYUW122_Lite.pdf)
- [RYUW122 データシート](https://reyax.com/upload/products_download/download_file/RYUW122_EN.pdf)
- [RYUW122 ATコマンドガイド](https://reyax.com/upload/products_download/download_file/AT_Command_RYUW122.pdf)
- [Arduino-ESP32 Serial (UART) API](https://docs.espressif.com/projects/arduino-esp32/en/latest/libraries/serial.html)
- [ESP32 Arduino USB HW CDCの送信待ちに関する報告](https://github.com/espressif/arduino-esp32/issues/9043)
- [参考実装：UWB RYUW122 test code（GitHub Gist）](https://gist.github.com/devemin/e1ae519a76381ce28f71b87dd376a482)
