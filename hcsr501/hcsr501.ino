
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

#define SDA_PIN      1
#define SCL_PIN      2
#define PIR_PIN      4
#define BUZZER_PIN   20

#define SCREEN_WIDTH  128
#define SCREEN_HEIGHT 64

Adafruit_SSD1306 display(
    SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, -1
);

int prevState = LOW;

unsigned long onStartTime = 0;
unsigned long onDuration = 0;
unsigned long lastUpdateTime = 0;

void setup() {
    Serial.begin(115200);

    pinMode(PIR_PIN, INPUT);
    pinMode(BUZZER_PIN, OUTPUT);

    Wire.begin(SDA_PIN, SCL_PIN);

    if (!display.begin(
        SSD1306_SWITCHCAPVCC, 0x3C, true, false)) {
        Serial.println("OLED initialization failed");
        while (1) {
            delay(100);
        }
    }

    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE);
    display.setTextSize(2);
    display.setCursor(0, 0);
    display.println("WARMING");
    display.println("UP...");
    display.display();

    // センサの安定待ち
    //delay(60000);
}

void loop() {
    int state = digitalRead(PIR_PIN);
    unsigned long now = millis();

    // LOWからHIGHに変化
    if (state == HIGH && prevState == LOW) {
        onStartTime = now;
        onDuration = 0;

        tone(BUZZER_PIN, 2000, 100);
        Serial.println("Motion detected");
    }

    // HIGHの継続時間を計算
    if (state == HIGH) {
        onDuration = now - onStartTime;
    }

    // HIGHからLOWに変化
    if (state == LOW && prevState == HIGH) {
        onDuration = now - onStartTime;

        Serial.print("ON duration: ");
        Serial.print(onDuration / 1000.0, 1);
        Serial.println(" sec");
    }

    // OLEDを100msごとに更新
    if (now - lastUpdateTime >= 100) {
        lastUpdateTime = now;

        display.clearDisplay();

        display.setTextSize(1);
        display.setCursor(0, 0);
        display.println("HC-SR501");

        display.setTextSize(2);
        display.setCursor(0, 16);

        if (state == HIGH) {
            display.println("DETECTED");

            display.setCursor(0, 40);
            display.print(onDuration / 1000.0, 1);
            display.print(" sec");

        } else {
            display.println("NO MOTION");

            display.setTextSize(1);
            display.setCursor(0, 36);
            display.println("Last ON duration:");

            display.setTextSize(2);
            display.setCursor(0, 48);
            display.print(onDuration / 1000.0, 1);
            display.print(" sec");
        }

        display.display();
    }

    prevState = state;

    delay(10);
}
