#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Preferences.h>     // ESP32のNVSに設定値を保存

// 動作モード設定
#define MODE_TAG 0              //測定対象
#define MODE_ANCHOR 1           //基準
#define UWB_MODE MODE_ANCHOR
//#define UWB_MODE MODE_TAG

// GPIO設定
#define UWB_RX  4
#define UWB_TX  5
#define UWB_RST 6

// スイッチ設定（押下時LOW）
#define SW1_PIN 21              // キャリブレーション / 測定周期確定
#define SW2_PIN 3               // 測定周期設定 / キャリブレーション実行
#define SW3_PIN 9               // RAW/AVE切替 / 周期+100ms / キャリブレーション中止
#define SW4_PIN 8               // 周期-100ms / 一時停止・再開
#define CAL_REFERENCE_CM 15     // 基準距離(cm)
#define CAL_MIN_CM (-100)       // AT+CAL設定範囲
#define CAL_MAX_CM 100
#define SW_DEBOUNCE_MS 30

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

#define MEASURE_INTERVAL    1000    // NVSに設定値がない場合の初期周期(ms)
#define MEASURE_INTERVAL_MIN 100    // 最小測定周期(ms)
#define MEASURE_INTERVAL_MAX 3000   // 最大測定周期(ms)
#define MEASURE_INTERVAL_STEP 100   // 周期の変更幅(ms)
#define RANGING_TIMEOUT     2000    // 測距結果のタイムアウト時間(ms)
#define NO_SIGNAL_COUNT     3       // 通信途絶と判定する連続失敗回数
#define AVERAGE_SAMPLES     10      // 移動平均の測距回数
#define MODE_NOTICE_MS      1000    // RAW/AVE切替表示時間(ms)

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

#if UWB_MODE == MODE_ANCHOR
bool calibrationMode = false;
// キャリブレーション画面に表示する現在のAT+CAL設定値
int currentCalibrationCm = 0;
bool calibrationValueKnown = false;
bool measurementPaused = false;

// 移動平均設定（起動時はRAW MODE）
bool averageMode = false;
int distanceSamples[AVERAGE_SAMPLES] = {0};
uint8_t sampleIndex = 0;
uint8_t sampleCount = 0;
int64_t sampleSum = 0;
bool normalDistanceValid = false;

// モード切替時の一時表示
bool modeNoticeActive = false;
unsigned long modeNoticeStart = 0;

// 移動平均の履歴を初期化
void resetDistanceAverage(){
    sampleIndex = 0;
    sampleCount = 0;
    sampleSum = 0;
}

// 有効な測距結果だけをリングバッファに追加
// RAW MODE中も履歴を蓄積し、AVE MODEへの切替時に利用する
void addDistanceSample(int distance){
    if (sampleCount == AVERAGE_SAMPLES) {
        sampleSum -= distanceSamples[sampleIndex];
    } else {
        sampleCount++;
    }

    distanceSamples[sampleIndex] = distance;
    sampleSum += distance;
    sampleIndex = (sampleIndex + 1) % AVERAGE_SAMPLES;
}

// OLEDに表示する距離を取得（cm単位）
int getDisplayDistance(int rawDistance){
    if (!averageMode || sampleCount == 0) return rawDistance;

    // 10回未満は取得済みの有効データで平均し、整数cmに四捨五入
    return (int)((sampleSum + sampleCount / 2) / sampleCount);
}

// 測定周期設定
#define NVS_NAMESPACE "uwb_demo"
#define NVS_INTERVAL_KEY "interval_ms"
uint32_t measureInterval = MEASURE_INTERVAL;     // 実際に使用する測定周期
uint32_t editingInterval = MEASURE_INTERVAL;     // 設定画面で変更中の周期
bool intervalSettingMode = false;
bool swRaw[4] = {HIGH, HIGH, HIGH, HIGH};
bool swStable[4] = {HIGH, HIGH, HIGH, HIGH};
unsigned long swChangedAt[4] = {0, 0, 0, 0};
const int swPins[4] = {SW1_PIN, SW2_PIN, SW3_PIN, SW4_PIN};

// 測定周期の設定値をチェック
bool isValidMeasureInterval(uint32_t interval){
    return interval >= MEASURE_INTERVAL_MIN &&
           interval <= MEASURE_INTERVAL_MAX &&
           interval % MEASURE_INTERVAL_STEP == 0;
}

// 起動時にNVSから測定周期を読み出す
void loadMeasureInterval(){
    measureInterval = MEASURE_INTERVAL;
    Preferences preferences;

    // 保存値がない初回起動時もデフォルト周期で動作する
    if (preferences.begin(NVS_NAMESPACE, true)) {
        uint32_t savedInterval = preferences.getUInt(
            NVS_INTERVAL_KEY, MEASURE_INTERVAL
        );
        preferences.end();

        if (isValidMeasureInterval(savedInterval)) {
            measureInterval = savedInterval;
        }
    }

    Serial.printf("Measure interval: %lu ms\n", (unsigned long)measureInterval);
}

// SW1で確定した測定周期をNVSに保存する
bool saveMeasureInterval(uint32_t interval){
    if (!isValidMeasureInterval(interval)) return false;

    Preferences preferences;
    if (!preferences.begin(NVS_NAMESPACE, false)) return false;

    // 同じ値ならフラッシュに再書き込みしない
    uint32_t savedInterval = preferences.getUInt(NVS_INTERVAL_KEY, 0);
    bool saved = (savedInterval == interval);

    if (!saved) {
        saved = preferences.putUInt(NVS_INTERVAL_KEY, interval) == sizeof(uint32_t);

        // 保存内容を読み返して確認する
        if (saved) {
            saved = preferences.getUInt(NVS_INTERVAL_KEY, 0) == interval;
        }
    }

    preferences.end();
    return saved;
}

// スイッチ初期化
void initSwitches(){
    for (int i = 0; i < 4; i++) {
        pinMode(swPins[i], INPUT_PULLUP);
        swRaw[i] = swStable[i] = digitalRead(swPins[i]);
        swChangedAt[i] = millis();
    }
}

// チャタリング除去・押下エッジ検出（長押しで再実行しない）
bool switchPressed(int index){
    bool level = digitalRead(swPins[index]);
    unsigned long now = millis();
    if (level != swRaw[index]) {
        swRaw[index] = level;
        swChangedAt[index] = now;
    }
    if (level != swStable[index] &&
        now - swChangedAt[index] >= SW_DEBOUNCE_MS) {
        swStable[index] = level;
        return level == LOW;
    }
    return false;
}
#endif

// 測距成功率を計算
int getSuccessRate(){
    if (measureCount == 0) return 0;
    return (int)(successCount * 100ULL / measureCount);
}

#if UWB_MODE == MODE_ANCHOR
// 通常画面のDISTANCE行右側に一時的にモード名を描画する
// display.display()は呼び出し元で実行
void drawModeNotice(){
    if (!modeNoticeActive) return;

    // 測距応答待ちなどで1秒を経過した場合は描画しない
    if (millis() - modeNoticeStart >= MODE_NOTICE_MS) {
        modeNoticeActive = false;
        return;
    }

    display.fillRect(80, 16, 48, 8, SSD1306_BLACK);
    display.setTextColor(SSD1306_WHITE);
    display.setTextSize(1);
    display.setCursor(80, 16);
    display.print(averageMode ? "AVE MODE" : "RAW MODE");
}

// 一時表示を消去（他の表示内容は維持）
void clearModeNotice(){
    if (!modeNoticeActive) return;
    modeNoticeActive = false;
    if (!oledReady) return;

    display.fillRect(80, 16, 48, 8, SSD1306_BLACK);
    display.display();
}
#endif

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

#if UWB_MODE == MODE_ANCHOR
    drawModeNotice();
#endif
    display.display();
}

#if UWB_MODE == MODE_ANCHOR
// 一時停止・再開時は右上の表示だけを更新
// 距離・RSSI・応答時間など、その他の表示はそのまま保持する
void showPauseStatus(bool paused){
    if (!oledReady) return;

    // 成功率の表示領域だけを消去（PAUSEDは6文字×6px）
    display.fillRect(92, 0, 36, 8, SSD1306_BLACK);
    display.setTextColor(SSD1306_WHITE);
    display.setTextSize(1);

    if (paused) {
        display.setCursor(92, 0);
        display.print("PAUSED");
    } else if (measureCount > 0) {
        display.setCursor(100, 0);
        display.print(getSuccessRate());
        display.print("%");
    }

    display.display();
}
#endif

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
    // 100cm未満はcm、100cm以上はmで表示
    if (distance < 100) {
        display.print(distance);
        display.setTextSize(2);
        display.print("cm");
    } else {
        display.print(distance / 100.0f, 2);
        display.setTextSize(2);
        display.print("m");
    }

    // RSSI表示
    display.setTextSize(1);
    display.setCursor(0, 56);
    display.print("RSSI: ");
    display.print(rssiValue);

    // 測距応答時間表示(ms)
    display.setCursor(80, 56);
    display.print(responseTimeUs / 1000.0f, 1);
    display.print("ms");

#if UWB_MODE == MODE_ANCHOR
    drawModeNotice();
#endif
    display.display();
}

#if UWB_MODE == MODE_ANCHOR
// OLED測定周期設定画面
void showIntervalScreen(bool saveFailed = false){
    if (!oledReady) return;

    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE);
    display.setTextSize(1);
    display.setCursor(0, 0);
    display.println("MEASURE INTERVAL");
    display.drawFastHLine(0, 12, 128, SSD1306_WHITE);

    display.setCursor(0, 16);
    if (saveFailed) {
        display.println("NVS SAVE ERROR");
    } else {
        display.print("Current: ");
        display.print(measureInterval);
        display.println("ms");
    }

    // 変更中の測定周期を大きく表示
    display.setTextSize(2);
    display.setCursor(0, 27);
    display.print(editingInterval);
    display.print(" ms");

    display.setTextSize(1);
    display.setCursor(0, 45);
    display.println("SW3:+100 SW4:-100");
    display.setCursor(0, 56);
    display.println("SW1: Save");
    display.display();
}

// OLEDキャリブレーション画面
void showCalibrationScreen(const String& status = ""){
    if (!oledReady) return;

    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE);
    display.setTextSize(1);
    display.setCursor(0, 0);
    display.println("CALIBRATION");
    display.drawFastHLine(0, 12, 128, SSD1306_WHITE);
    display.setCursor(0, 17);
    if (status.length() == 0) {
        display.println("Place units");
        display.print(CAL_REFERENCE_CM);
        display.println("cm apart");
    } else {
        display.println(status);
    }
    // 現在の距離補正値を表示（0cmは補正なし）
    display.setCursor(0, 35);
    display.print("CAL: ");
    if (!calibrationValueKnown) {
        display.println("ERROR");
    } else if (currentCalibrationCm == 0) {
        display.println("NONE");
    } else {
        if (currentCalibrationCm > 0) display.print("+");
        display.print(currentCalibrationCm);
        display.println(" cm");
    }

    display.setCursor(0, 45);
    display.println("SW2: Measure/Save");
    display.setCursor(0, 56);
    display.println("SW3: Cancel");
    display.display();
}

// OLEDキャリブレーション結果画面
void showCalibrationResult(int measuredCm, int newCalCm){
    if (!oledReady) return;

    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE);
    display.setTextSize(1);
    display.setCursor(0, 0);
    display.println("CALIBRATION SAVED");
    display.drawFastHLine(0, 12, 128, SSD1306_WHITE);
    display.setCursor(0, 18);
    display.print("Measured: ");
    display.print(measuredCm);
    display.println(" cm");
    display.setCursor(0, 31);
    display.print("Offset: ");
    if (newCalCm > 0) display.print("+");
    display.print(newCalCm);
    display.println(" cm");
    display.setCursor(0, 53);
    display.println("Return to ranging...");
    display.display();
}
#endif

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
    // AT+CALによる補正はRYUW122内部で実施済み
    // ESP32側では補正値を重ねて加算しない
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
bool sendCommand(const String& command, bool ranging = false){

    // 設定変更後の内部処理完了を待つ
    // 待ち時間がないとAT+CHANNELなどで応答タイムアウトが発生
    if (!ranging) {
        delay(1000);
    }

    // 前のコマンドの残留応答を破棄
    String pending;
    while (readUWBLine(pending)) {
        Serial.print("RX (old): ");
        Serial.println(pending);
    }
    receiveBuffer = "";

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

#if UWB_MODE == MODE_ANCHOR
// 現在の距離補正値をRYUW122から取得（AT+CAL?）
bool readCalibration(int& calCm){
    delay(1000);
    String response;
    while (readUWBLine(response)) {
        Serial.print("RX (old): ");
        Serial.println(response);
    }
    receiveBuffer = "";

    Serial.println("TX: AT+CAL?");
    Serial1.print("AT+CAL?\r\n");
    Serial1.flush();

    unsigned long start = millis();
    while (millis() - start < 5000) {
        if (readUWBLine(response)) {
            Serial.print("RX: ");
            Serial.println(response);

            if (response.startsWith("+ERR")) return false;
            if (!response.startsWith("+CAL=")) continue;

            // 例：+CAL=-8（符号付き整数）
            String value = response.substring(5);
            value.trim();
            if (value.length() == 0 || value.length() > 4) return false;

            int first = (value[0] == '-' || value[0] == '+') ? 1 : 0;
            if (first == value.length()) return false;
            for (int i = first; i < value.length(); i++) {
                if (!isDigit(value[i])) return false;
            }

            int parsed = value.toInt();
            if (parsed < CAL_MIN_CM || parsed > CAL_MAX_CM) return false;
            calCm = parsed;
            return true;
        }
        delay(1);
    }

    Serial.println("CAL query timeout");
    return false;
}

// 測距要求（通常測定とキャリブレーションで共用）
bool measureDistance(){
    distanceCm = -1;
    rssiValue = "--";
    responseTimeUs = 0;

    String payload = ANCHOR_PAYLOAD;
    return sendCommand("AT+ANCHOR_SEND=" + String(TAG_ADDRESS) + "," +
                       String(payload.length()) + "," + payload, true);
}

// キャリブレーション実行
// 成功時だけ書き込み、通常測定の成功率には含めない
bool calibrateDistance(){
    showOLEDStatus("CAL...");
    int currentCalCm = 0;
    calibrationValueKnown = readCalibration(currentCalCm);
    if (!calibrationValueKnown) {
        showCalibrationScreen("CAL read error");
        return false;
    }
    currentCalibrationCm = currentCalCm;

    // SW2押下後、新しい測距結果を取得する
    if (!measureDistance()) {
        showCalibrationScreen("No data. Retry SW2");
        return false;
    }

    int measuredCm = distanceCm;

    // 0cmは既存補正により下限に丸められている可能性がある
    // この場合は元の距離が特定できないため保存しない
    if (measuredCm <= 0) {
        showCalibrationScreen("0cm. Check position");
        return false;
    }

    // 測距結果には現在のAT+CAL補正が反映されている
    // 既存補正値に今回の差分を加算して新しい補正値を算出
    long newCal = (long)currentCalCm + CAL_REFERENCE_CM - measuredCm;

    Serial.printf("CAL: measured=%d cm, reference=%d cm, old=%d cm, new=%ld cm\n",
                  measuredCm, CAL_REFERENCE_CM, currentCalCm, newCal);

    // AT+CALの設定範囲外なら変更せず、再試行を促す
    if (newCal < CAL_MIN_CM || newCal > CAL_MAX_CM) {
        showCalibrationScreen("CAL out of range");
        return false;
    }

    int newCalCm = (int)newCal;

    // 同値の場合はフラッシュへの不要な書き込みを行わない
    if (newCalCm != currentCalCm) {
        bool saved = sendCommand("AT+CAL=" + String(newCalCm));

        // +OKの有無に加え、設定値を読み返して確認する
        int actualCalCm = 0;
        calibrationValueKnown = readCalibration(actualCalCm);
        if (calibrationValueKnown) currentCalibrationCm = actualCalCm;
        if (!calibrationValueKnown || actualCalCm != newCalCm) {
            Serial.println("CAL save could not be verified");
            showCalibrationScreen("CAL verify error");
            return false;
        }
        if (!saved) Serial.println("CAL saved (verified by query)");
    }

    Serial.println("Calibration Saved");
    showCalibrationResult(measuredCm, newCalCm);
    delay(1500);
    return true;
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

        // AT+CALはモジュール内フラッシュに保存される
        // 起動時に上書きせず、前回のキャリブレーション値を使用
    #else
        if (!sendCommand("AT+ADDRESS=" + String(TAG_ADDRESS))) return false;
        //TAGの無線回路の動作時間と停止時間を設定 TAGのみ
        //例えば、AT+TAGD=1000,1000 とすると、1秒間動作して1秒間停止する省電力動作になります
        if (!sendCommand("AT+TAGD=0,0")) return false;

        //ANCHORから測距要求を受けた際に返すデータを設定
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
        loadMeasureInterval();
        initSwitches();
        showOLEDStatus("WAIT...");
        #else
        showOLEDStatus("READY");
        #endif
    } else {
        Serial.println("UWB Initialization Failed");
        showOLEDStatus("ERROR");
    }
}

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

        // モード切替表示は測距を止めずに約1秒後に消去する
        if (modeNoticeActive && millis() - modeNoticeStart >= MODE_NOTICE_MS) {
            clearModeNotice();
        }

        // 毎回全スイッチの状態を更新
        bool sw1 = switchPressed(0);
        bool sw2 = switchPressed(1);
        bool sw3 = switchPressed(2);
        bool sw4 = switchPressed(3);

        // 測定周期設定中は通常測定を停止し、ボタンの役割を切り替える
        if (intervalSettingMode) {
            if (sw1) {
                // 保存に成功した場合のみ新しい周期を反映する
                if (saveMeasureInterval(editingInterval)) {
                    measureInterval = editingInterval;
                    intervalSettingMode = false;
                    Serial.printf("Measure interval saved: %lu ms\n",
                                  (unsigned long)measureInterval);

                    showOLEDStatus("WAIT...");
                    // 設定終了後すぐに測距を開始
                    lastMeasure = millis() - measureInterval;
                } else {
                    Serial.println("NVS save failed");
                    showIntervalScreen(true);
                }
            } else if (sw3) {
                // 3000msを超えないように100ms加算
                if (editingInterval < MEASURE_INTERVAL_MAX) {
                    editingInterval += MEASURE_INTERVAL_STEP;
                }
                showIntervalScreen();
            } else if (sw4) {
                // 100msを下回らないように100ms減算
                if (editingInterval > MEASURE_INTERVAL_MIN) {
                    editingInterval -= MEASURE_INTERVAL_STEP;
                }
                showIntervalScreen();
            }

            delay(1);
            return;
        }

        // SW4を押すたびに通常測定の一時停止・再開を切り替える
        // キャリブレーション中はSW4の操作を無効にする
        if (!calibrationMode && sw4) {
            measurementPaused = !measurementPaused;

            if (measurementPaused) {
                clearModeNotice();
                Serial.println("Measurement Paused");
                showPauseStatus(true);
            } else {
                Serial.println("Measurement Resumed");
                // 停止前の距離を混ぜずに、新しい測距結果から平均を開始
                resetDistanceAverage();
                normalDistanceValid = false;
                showPauseStatus(false);
                // 再開後すぐに測距を開始する
                lastMeasure = millis() - measureInterval;
            }

            delay(1);
            return;
        }

        // 一時停止中は測距要求、成功率・通信途絶のカウントを停止
        // SW4で再開するまでSW1～SW3の操作も無効にする
        if (measurementPaused) {
            delay(1);
            return;
        }

        // 通常測定中にSW1を押すとキャリブレーションモードへ
        if (!calibrationMode && sw1) {
            calibrationMode = true;
            // 補正値が変わる可能性があるため平均履歴を初期化
            modeNoticeActive = false;
            resetDistanceAverage();
            normalDistanceValid = false;

            // キャリブレーション画面に入るたびに現在の補正値を取得
            showOLEDStatus("CAL READ");
            calibrationValueKnown = readCalibration(currentCalibrationCm);
            showCalibrationScreen();
            return;
        }

        // キャリブレーションモード中は通常測定を停止
        if (calibrationMode) {
            // SW3を優先：測距・保存を行わず通常測定へ戻る
            if (sw3) {
                calibrationMode = false;
                consecutiveFailures = 0;
                showOLEDStatus("WAIT...");
                lastMeasure = millis() - measureInterval;
            } else if (sw2) {
                // SW2を押した時点で測距し補正値を保存
                if (calibrateDistance()) {
                    calibrationMode = false;
                    consecutiveFailures = 0;
                    showOLEDStatus("WAIT...");
                    lastMeasure = millis() - measureInterval;
                }
            }
            delay(1);
            return;
        }

        // 通常測定中にSW2を押すと測定周期設定画面へ
        if (sw2) {
            intervalSettingMode = true;
            modeNoticeActive = false;
            normalDistanceValid = false;
            editingInterval = measureInterval;
            showIntervalScreen();
            return;
        }

        // 通常測定中にSW3を押すとRAW/AVE MODEを切り替える
        if (sw3) {
            averageMode = !averageMode;
            modeNoticeActive = true;
            modeNoticeStart = millis();

            Serial.println(averageMode ? "AVE MODE" : "RAW MODE");

            // 有効な直近の測距結果があれば切替後の距離をすぐに表示
            if (normalDistanceValid) {
                showDistance(getDisplayDistance(distanceCm));
            } else if (oledReady) {
                // 未測距・通信エラー時も現在のステータス表示を維持する
                drawModeNotice();
                display.display();
            }
        }

        if (millis() - lastMeasure >= measureInterval) {
            lastMeasure = millis();
            // 測距要求回数をカウント
            measureCount++;

            if (measureDistance()) {
                // 測距成功回数をカウント
                successCount++;
                // 連続失敗回数をリセット
                consecutiveFailures = 0;
                // AT+CAL補正済みの有効な測距結果を移動平均に追加
                addDistanceSample(distanceCm);
                normalDistanceValid = true;

                // RAWまたはAVEの距離・RSSI・成功率を表示
                showDistance(getDisplayDistance(distanceCm));
            } else {
                // 連続失敗回数をカウント
                consecutiveFailures++;
                normalDistanceValid = false;
                Serial.println("Ranging Failed");
                // 連続して3回失敗したら通信途絶と判定
                if (consecutiveFailures >= NO_SIGNAL_COUNT) {
                    // 通信復帰時に古い測距結果が混ざらないようにする
                    resetDistanceAverage();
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
