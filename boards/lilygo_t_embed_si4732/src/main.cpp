#include <Adafruit_ST7789.h>
#include <Arduino.h>
#include <SD.h>
#include <SPI.h>
#include <Wire.h>

namespace {
constexpr int lcdBacklight = 15;
constexpr int encoderA = 1;
constexpr int encoderB = 2;
constexpr int encoderButton = 0;
constexpr int tunerReset = 16;
constexpr int sdSelect = 39;
constexpr int radioSelect = 44;

SPIClass lcdBus(FSPI);
SPIClass storageBus(HSPI);
Adafruit_ST7789 lcd(&lcdBus, 10, 13, 9);

bool tunerPresent(uint8_t address) {
    Wire.beginTransmission(address);
    return Wire.endTransmission() == 0;
}

int radioVersion() {
    storageBus.beginTransaction(SPISettings(1000000, MSBFIRST, SPI_MODE0));
    digitalWrite(radioSelect, LOW);
    const unsigned long started = micros();
    while (digitalRead(38) && micros() - started < 2000) {}
    int version = -1;
    if (!digitalRead(38)) {
        storageBus.transfer(0x31 | 0xC0);
        version = storageBus.transfer(0);
    }
    digitalWrite(radioSelect, HIGH);
    storageBus.endTransaction();
    return version;
}
}

void setup() {
    pinMode(46, OUTPUT);
    digitalWrite(46, HIGH);
    pinMode(lcdBacklight, OUTPUT);
    digitalWrite(lcdBacklight, LOW);
    pinMode(encoderA, INPUT_PULLUP);
    pinMode(encoderB, INPUT_PULLUP);
    pinMode(encoderButton, INPUT_PULLUP);
    pinMode(43, INPUT);
    digitalWrite(sdSelect, HIGH);
    digitalWrite(radioSelect, HIGH);
    pinMode(sdSelect, OUTPUT);
    pinMode(radioSelect, OUTPUT);

    lcdBus.begin(12, -1, 11, 10);
    lcd.init(170, 320);
    lcd.setRotation(1);
    lcd.fillScreen(ST77XX_BLACK);
    digitalWrite(lcdBacklight, HIGH);
    lcd.setTextColor(ST77XX_WHITE, ST77XX_BLACK);
    lcd.setTextSize(2);
    lcd.setCursor(8, 8);
    lcd.println("T-Embed SI4732");

    Wire.begin(18, 8);
    digitalWrite(tunerReset, LOW);
    pinMode(tunerReset, OUTPUT);
    delay(10);
    digitalWrite(tunerReset, HIGH);
    delay(20);
    lcd.printf("SI4732 I2C: %s\n", tunerPresent(0x11) || tunerPresent(0x63) ? "ACK" : "no ACK");

    storageBus.begin(40, 38, 41);
    const int version = radioVersion();
    if (version > 0 && version < 255) {
        lcd.printf("CC1101 VER: 0x%02X\n", static_cast<unsigned>(version));
    } else {
        lcd.println("CC1101: no response");
    }
    lcd.printf("microSD: %s\n", SD.begin(sdSelect, storageBus) ? "mounted" : "unavailable");
}

void loop() {
    static int previous = -1;
    int state = (digitalRead(encoderA) << 2) | (digitalRead(encoderB) << 1) | digitalRead(encoderButton);
    if (state != previous) {
        lcd.setCursor(0, 100);
        lcd.printf("Encoder A:%d B:%d SW:%d", (state >> 2) & 1, (state >> 1) & 1, state & 1);
        previous = state;
    }
    delay(5);
}
