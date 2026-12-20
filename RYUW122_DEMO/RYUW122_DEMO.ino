#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

// 動作モード設定
#define MODE_TAG 0              //測定対象
#define MODE_ANCHOR 1           //基準
//#define UWB_MODE MODE_ANCHOR
#define UWB_MODE MODE_TAG

// GPIO設定
#define UWB_RX  4
#define UWB_TX  5
#define UWB_RST 6

// OLED設定
#define OLED_SDA     1
#define OLED_SCL     2
#define OLED_ADDRESS 0x3C
#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, -1);

// UWB設定
#define NETWORK_ID     "KUMITATE"
#define ANCHOR_ADDRESS "ANCHOR01"
#define TAG_ADDRESS    "TAG00001"
#define NETWORK_KEY    "00000000000000000000000000000000"

#define MEASURE_INTERVAL    1000    //測定周期
#define RANGING_TIMEOUT     2000    // 測距結果のタイムアウト時間(ms)
#define NO_SIGNAL_COUNT     3       // 通信途絶と判定する連続失敗回数

// UWB通信時のペイロード 1byte
#define ANCHOR_PAYLOAD "P"
#define TAG_PAYLOAD    "R"
// 4バイトの場合
//#define ANCHOR_PAYLOAD "PING"
//#define TAG_PAYLOAD    "PONG"

// 測距応答時間(us)
unsigned long responseTimeUs = 0;

// 測距成功率の計算用
unsigned long measureCount = 0;
unsigned long successCount = 0;
unsigned long consecutiveFailures = 0;

// RSSI受信値
String rssiValue = "--";

bool initialized = false;
bool oledReady = false;

int distanceCm = -1;
String receiveBuffer = "";

// 測距成功率を計算
int getSuccessRate(){
    if (measureCount == 0) return 0;
    return (int)(successCount * 100ULL / measureCount);
}

// OLEDステータス表示
void showOLEDStatus(const String& status){
    if (!oledReady) return;

    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE);
    display.setTextSize(1);
    display.setCursor(0, 0);

#if UWB_MODE == MODE_ANCHOR
    display.println("UWB ANCHOR");

    // 測距成功率
    if (measureCount > 0) {
        display.setCursor(100, 0);
        display.print(getSuccessRate());
        display.print("%");
    }
#else
    display.println("UWB TAG");
#endif

    display.drawFastHLine(0, 12, 128, SSD1306_WHITE);

    display.setTextSize(2);
    display.setCursor(0, 28);
    display.println(status);

    display.display();
}

// OLED距離表示
void showDistance(int distance){
    if (!oledReady) return;

    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE);

    // 動作モード表示
    display.setTextSize(1);
    display.setCursor(0, 0);
    display.print("UWB ANCHOR");

    // 測距成功率表示
    display.setCursor(100, 0);
    display.print(getSuccessRate());
    display.print("%");

    display.drawFastHLine(0, 12, 128, SSD1306_WHITE);

    display.setCursor(0, 16);
    display.println("DISTANCE");

    // 測定距離を大きく表示
    display.setTextSize(3);
    display.setCursor(0, 27);
    display.print(distance);

    display.setTextSize(2);
    display.print("cm");

    // RSSI表示
    display.setTextSize(1);
    display.setCursor(0, 56);
    display.print("RSSI: ");
    display.print(rssiValue);

    // 測距応答時間表示(ms)
    display.setCursor(80, 56);
    display.print(responseTimeUs / 1000.0f, 1);
    display.print("ms");

    display.display();
}

// OLED初期設定
void initOLED(){
    Wire.begin(OLED_SDA, OLED_SCL);
    // I2Cの初期化はWire.begin()で実施済み
    oledReady = display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDRESS, true, false);

    if (!oledReady) {
        Serial.println("OLED Initialization Failed");
        return;
    }

    showOLEDStatus("INIT...");
}

// ハードウェアリセット
void resetUWB(){
    pinMode(UWB_RST, OUTPUT);

    digitalWrite(UWB_RST, HIGH);
    delay(20);

    digitalWrite(UWB_RST, LOW);
    delay(200);

    digitalWrite(UWB_RST, HIGH);
    delay(1200);
}

// UART受信データを1行ずつ取得
bool readUWBLine(String& response){
    while (Serial1.available()) {

        char c = Serial1.read();

        if (c == '\n') {
            response = receiveBuffer;
            receiveBuffer = "";
            response.trim();

            if (response.length() > 0) return true;

        } else if (c != '\r') {
            receiveBuffer += c;
        }
    }

    return false;
}

// 受信データの解析
#if 0
void processResponse(const String& response){
    Serial.print("RX: ");
    Serial.println(response);

    // ANCHORの距離測定結果を解析
    // 例：+ANCHOR_RCV=TAG00001,0,,37 cm
    if (response.startsWith("+ANCHOR_RCV=")) {

        // 3番目のカンマを検索
        int pos1 = response.indexOf(',');
        if (pos1 < 0) return;

        int pos2 = response.indexOf(',', pos1 + 1);
        if (pos2 < 0) return;

        int pos3 = response.indexOf(',', pos2 + 1);
        if (pos3 < 0) return;

        // 距離を表す文字列を取得
        int cmPos = response.indexOf("cm", pos3 + 1);
        if (cmPos < 0) return;

        String distanceStr = response.substring(
            pos3 + 1, cmPos
        );

        distanceStr.trim();

        if (distanceStr.length() == 0) return;
        if (!isDigit(distanceStr[0])) return;

        // 文字列を整数に変換
        distanceCm = distanceStr.toInt();

        Serial.print("Distance: ");
        Serial.print(distanceCm);
        Serial.println(" cm");

        // OLEDに距離を表示
        showDistance(distanceCm);
    }
}
#endif
// 受信データの解析
bool processResponse(const String& response){
    Serial.print("RX: ");
    Serial.println(response);

    // ANCHORの距離測定結果を解析
    // 例：+ANCHOR_RCV=TAG00001,0,,125 cm,-68
    if (!response.startsWith("+ANCHOR_RCV=")) return false;

    // 3番目のカンマを検索
    int pos1 = response.indexOf(',');
    if (pos1 < 0) return false;

    int pos2 = response.indexOf(',', pos1 + 1);
    if (pos2 < 0) return false;

    int pos3 = response.indexOf(',', pos2 + 1);
    if (pos3 < 0) return false;

    // 測定対象のTAGアドレスを確認
    String tagAddress = response.substring(
        response.indexOf('=') + 1, pos1
    );

    tagAddress.trim();

    if (tagAddress != TAG_ADDRESS) return false;

    // 距離を表す文字列を取得
    int cmPos = response.indexOf("cm", pos3 + 1);
    if (cmPos < 0) return false;

    String distanceStr = response.substring(
        pos3 + 1, cmPos
    );

    distanceStr.trim();

    if (distanceStr.length() == 0) return false;

    // 距離が数値であることを確認
    for (int i = 0; i < distanceStr.length(); i++) {
        if (!isDigit(distanceStr[i])) return false;
    }

    // 文字列を整数に変換
    distanceCm = distanceStr.toInt();

    // 距離情報の後ろにあるRSSIを取得
    int pos4 = response.indexOf(',', cmPos + 2);

    rssiValue = "--";

    if (pos4 >= 0) {
        String value = response.substring(pos4 + 1);
        value.trim();

        if (value.length() > 0) {
            rssiValue = value;
        }
    }

    Serial.print("Distance: ");
    Serial.print(distanceCm);
    Serial.println(" cm");

    Serial.print("RSSI: ");
    Serial.println(rssiValue);

    // 有効な距離測定結果を受信
    return true;
}

// ATコマンド送信・応答確認
#if 0 //old
bool sendCommand(const String& command, bool ranging = false){
    // 設定変更後の内部処理完了を待つ
    // 待ち時間がないとAT+CHANNELなどで応答タイムアウトが発生
    if (!ranging) {
        delay(1000);
    }


    Serial.print("TX: ");
    Serial.println(command);

    Serial1.print(command);
    Serial1.print("\r\n");
    Serial1.flush();

    unsigned long start = millis();

    while (millis() - start < 2000) {
        if (Serial1.available()) {
            String response = Serial1.readStringUntil('\n');
            response.trim();

            if (response.length() == 0) {
                continue;
            }
            Serial.print("RX: ");
            Serial.println(response);

            if (response == "+OK") {
                return true;
            }

            // 距離測定結果も正常応答として扱う
            if (ranging &&
                response.startsWith("+ANCHOR_RCV=")) {
                return true;
            }

            if (response.startsWith("+ERR")) {
                return false;
            }
        }

        delay(1);
    }

    Serial.println("Response timeout");
    return false;
}
#elif 0 //old2
// ATコマンド送信・応答確認
bool sendCommand(const String& command, bool ranging = false){
    // 設定変更後の内部処理完了を待つ
    // 待ち時間がないとAT+CHANNELなどでタイムアウトが発生
    if (!ranging) {
        delay(1000);
    }

    Serial.print("TX: ");
    Serial.println(command);

    Serial1.print(command);
    Serial1.print("\r\n");
    Serial1.flush();

    unsigned long start = millis();
    unsigned long timeout = ranging ? 2000 : 5000;

    while (millis() - start < timeout) {
        String response;
        if (readUWBLine(response)) {
            processResponse(response);
            if (response == "+OK") return true;

            // 距離測定結果も正常応答として扱う
            if (ranging && response.startsWith("+ANCHOR_RCV=")) return true;

            if (response.startsWith("+ERR")) return false;
        }

        delay(1);
    }

    Serial.println("Response timeout");
    return false;
}
#else
// ATコマンド送信・応答確認
bool sendCommand(const String& command, bool ranging = false){

    // 設定変更後の内部処理完了を待つ
    // 待ち時間がないとAT+CHANNELなどで応答タイムアウトが発生
    if (!ranging) {
        delay(1000);
    }

    Serial.print("TX: ");
    Serial.println(command);

    // ATコマンド送信直前の時刻を取得(us)
    unsigned long startUs = micros();

    Serial1.print(command);
    Serial1.print("\r\n");
    Serial1.flush();

    unsigned long start = millis();
    unsigned long timeout = ranging ? RANGING_TIMEOUT : 5000;

    while (millis() - start < timeout) {
        String response;
        if (readUWBLine(response)) {
            // 受信完了直後の時刻を取得(us)
            unsigned long receivedUs = micros();

            bool result = processResponse(response);
            if (response.startsWith("+ERR")) return false;
            // 初期設定時は+OKを受信した時点で終了
            if (!ranging && response == "+OK") return true;

            // 測距時は有効な距離測定結果を受信するまで待つ
            // +OKだけでは測距成功と判定しない
            if (ranging && result) {
                // 測距応答時間を計算(us)
                responseTimeUs = receivedUs - startUs;
                Serial.printf("Response Time: %.1f ms\n", responseTimeUs / 1000.0f);
                return true;
            }
        }

        delay(1);
    }

    Serial.println("Response timeout");
    return false;
}
#endif


// UWB初期設定
bool initUWB(){
    if (!sendCommand("AT")) return false;
    //動作モード設定 0:TAG, 1:ANCHOR, 2:SLEEP (TAGだとLED2が点滅)
    if (!sendCommand("AT+MODE=" + String(UWB_MODE))) return false;
    //UWBの通信周波数を設定 9:7987.2 MHz 技適の都合上9のみ
    if (!sendCommand("AT+CHANNEL=9")) return false;
    //無線通信のデータレートを設定　0: 850 Kbps (Default) 1: 6.8 Mbps
    if (!sendCommand("AT+BANDWIDTH=0")) return false;
    //通信するネットワークの識別名を設定
    if (!sendCommand("AT+NETWORKID=" + String(NETWORK_ID))) return false;
    //AES128暗号化キーを設定
    if (!sendCommand("AT+CPIN=" + String(NETWORK_KEY))) return false;

    //各モジュールの個別アドレスを設定
    #if UWB_MODE == MODE_ANCHOR
        if (!sendCommand("AT+ADDRESS=" + String(ANCHOR_ADDRESS))) return false;
        //RSSIの表示を有効にする 0:無効, 1:有効
        if (!sendCommand("AT+RSSI=1")) return false;
    #else
        if (!sendCommand("AT+ADDRESS=" + String(TAG_ADDRESS))) return false;
        //TAGの無線回路の動作時間と停止時間を設定 TAGのみ
        //例えば、AT+TAGD=1000,1000 とすると、1秒間動作して1秒間停止する省電力動作になります
        if (!sendCommand("AT+TAGD=0,0")) return false;

        //ANCHORから測距要求を受けた際に返すデータを設定
        //- 4：データのバイト数, - PONG：送信するデータ
        //ANCHORが要求するまで、TAG側でデータを保持します。
        //ペイロード長は文字列の長さから自動計算
        String payload = TAG_PAYLOAD;

        if (!sendCommand("AT+TAG_SEND=" + String(payload.length()) + "," + payload)) return false;
    #endif

    return true;
}

void setup(){
    Serial.begin(115200);
    // USB CDC未接続時のログ送信待ちによる処理遅延を防止
    Serial.setTxTimeoutMs(0);

    Serial1.begin(115200, SERIAL_8N1, UWB_RX, UWB_TX);

    delay(1000);

    // OLED初期化
    initOLED();

    resetUWB();

    // 起動時の受信データを破棄
    while (Serial1.available()) {
        Serial1.read();
    }

    #if UWB_MODE == MODE_ANCHOR
    Serial.println("=== UWB ANCHOR ===");
    #else
    Serial.println("=== UWB TAG ===");
    #endif

    initialized = initUWB();

    if (initialized) {
        Serial.println("UWB Ready");
        #if UWB_MODE == MODE_ANCHOR
        showOLEDStatus("WAIT...");
        #else
        showOLEDStatus("READY");
        #endif
    } else {
        Serial.println("UWB Initialization Failed");
        showOLEDStatus("ERROR");
    }
}

#if 0 //old
void loop(){
    if (!initialized) {
        delay(1000);
        return;
    }

    // 非同期の受信データを表示
    while (Serial1.available()) {
        Serial.write(Serial1.read());
    }

    #if UWB_MODE == MODE_ANCHOR
    static unsigned long lastMeasure = 0;
    if (millis() - lastMeasure >= MEASURE_INTERVAL) {
        lastMeasure = millis();
        //
        if (!sendCommand( "AT+ANCHOR_SEND=" + String(TAG_ADDRESS) + ",4,PING", true)) {
            Serial.println("Ranging Failed");
        }
    }

    #endif
    delay(1);
}
#elif 0 //old2
void loop(){
    if (!initialized) {
        delay(1000);
        return;
    }

    // 非同期の受信データを取得・解析
    String response;

    while (readUWBLine(response)) {
        processResponse(response);
    }

    #if UWB_MODE == MODE_ANCHOR

        static unsigned long lastMeasure = 0;

        if (millis() - lastMeasure >= MEASURE_INTERVAL) {
            lastMeasure = millis();

            if (!sendCommand("AT+ANCHOR_SEND=" + String(TAG_ADDRESS) + ",4,PING", true)) {
                Serial.println("Ranging Failed");
                showOLEDStatus("ERROR");
            }
        }

    #endif

    delay(1);
}
#else
void loop(){
    if (!initialized) {
        delay(1000);
        return;
    }

    // 非同期の受信データを表示
    String response;

    while (readUWBLine(response)) {
        Serial.print("RX: ");
        Serial.println(response);
    }

    #if UWB_MODE == MODE_ANCHOR
        static unsigned long lastMeasure = 0;
        if (millis() - lastMeasure >= MEASURE_INTERVAL) {
            lastMeasure = millis();
            // 測距要求回数をカウント
            measureCount++;

            distanceCm = -1;
            rssiValue = "--";
            responseTimeUs = 0;

            // ANCHORから送信するペイロード
            String payload = ANCHOR_PAYLOAD;

            if (sendCommand("AT+ANCHOR_SEND=" + String(TAG_ADDRESS) + "," + String(payload.length()) + "," + payload, true)) {
                // 測距成功回数をカウント
                successCount++;
                // 連続失敗回数をリセット
                consecutiveFailures = 0;
                // OLEDに距離・RSSI・成功率を表示
                showDistance(distanceCm);
            } else {
                // 連続失敗回数をカウント
                consecutiveFailures++;
                Serial.println("Ranging Failed");
                // 連続して3回失敗したら通信途絶と判定
                if (consecutiveFailures >= NO_SIGNAL_COUNT) {
                    showOLEDStatus("NO SIGNAL");
                } else {
                    showOLEDStatus("NO DATA");
                }
            }

            // 測距成功率をシリアルモニタに表示
            Serial.printf("Success: %lu/%lu (%d%%)\n", successCount, measureCount, getSuccessRate());
        }
    #endif

    delay(1);
}
#endif

