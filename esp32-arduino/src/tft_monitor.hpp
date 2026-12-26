#pragma once

#include <Arduino.h>
#include <TFT_eSPI.h>
#include "../../esp32/main/ds4_reports.hpp"

// All screen and button operations belong to Arduino's task, never BTstack.
class TftMonitor {
    static constexpr unsigned kPages = 3;
    static constexpr uint32_t kDebounceMs = 30;
    struct Button {
        uint8_t pin;
        int reading{HIGH}, stable{HIGH};
        uint32_t changed_at{};
    };
    TFT_eSPI tft_;
    TFT_eSprite frame_{&tft_};
    bool buffered_{};
    unsigned page_{};
    Button buttons_[2]{{0}, {35}};

    template <typename Canvas>
    void draw(Canvas& canvas, bool connected, bool has_report,
              const ds4::State& s, float deadzone) {
        canvas.fillScreen(TFT_BLACK);
        canvas.setTextFont(1);
        canvas.setTextSize(1);
        canvas.setTextWrap(false);
        canvas.setTextColor(TFT_CYAN, TFT_BLACK);
        canvas.setCursor(0, 0);
        constexpr const char* pages[] = {"Controls", "Motion", "Touch / raw"};
        canvas.printf("DS4 | %s | %u/3\n", pages[page_], page_ + 1);
        canvas.setTextColor(TFT_WHITE, TFT_BLACK);
        if (!connected) {
            canvas.printf("\nWaiting for DS4\n\nHold SHARE + PS to pair.\nPress PS to reconnect.\n");
        } else if (!has_report) {
            canvas.printf("\nDS4 connected\nWaiting for input reports...\n");
        } else {
            canvas.printf("Bluetooth/%s\n", s.extended ? "full" : "basic");
            const int battery = ds4::battery_percent(s.battery);
            if (!s.extended)
                canvas.printf("Battery: unavailable\n");
            else if (battery < 0)
                canvas.printf("Battery: unknown | USB:%s\n", s.battery & 16 ? "on" : "off");
            else
                canvas.printf("Battery: ~%d%% | USB:%s\n", battery, s.battery & 16 ? "on" : "off");
            if (page_ == 0) {
                constexpr const char* directions[] = {
                    "Up", "Up+Right", "Right", "Down+Right",
                    "Down", "Down+Left", "Left", "Up+Left"};
                canvas.printf("D-pad: %s\n", s.hat < 8 ? directions[s.hat] : "center");
                canvas.printf("Sq:%d Cross:%d Circle:%d Tri:%d\n",
                              !!(s.buttons[0] & 0x10), !!(s.buttons[0] & 0x20),
                              !!(s.buttons[0] & 0x40), !!(s.buttons[0] & 0x80));
                canvas.printf("L1:%d R1:%d L2:%d R2:%d\n",
                              !!(s.buttons[1] & 1), !!(s.buttons[1] & 2),
                              !!(s.buttons[1] & 4), !!(s.buttons[1] & 8));
                canvas.printf("Share:%d Opt:%d L3:%d R3:%d\n",
                              !!(s.buttons[1] & 0x10), !!(s.buttons[1] & 0x20),
                              !!(s.buttons[1] & 0x40), !!(s.buttons[1] & 0x80));
                canvas.printf("PS:%d Touch click:%d  (1=DOWN)\n",
                              !!(s.buttons[2] & 1), !!(s.buttons[2] & 2));
                for (int i = 0; i < 2; ++i)
                    canvas.printf("%s X:%+.3f Y:%+.3f\n", i ? "R" : "L",
                                  ds4::normalize_axis(s.sticks[i * 2], deadzone),
                                  ds4::normalize_axis(s.sticks[i * 2 + 1], deadzone));
                canvas.printf("L2:%.1f%% R2:%.1f%%\n", s.triggers[0] * 100.0 / 255,
                              s.triggers[1] * 100.0 / 255);
                canvas.printf("Stick Y: up is negative\n");
            } else if (page_ == 1) {
                if (!s.extended) {
                    canvas.printf("\nMotion / charging unavailable.\nReconnect for full reports.\n");
                } else {
                    canvas.printf("Charge: %s\n", ds4::battery_status(s.battery));
                    canvas.printf("Gyro XYZ (deg/s):\n%+.2f %+.2f %+.2f\n",
                                  s.gyro[0] / 16.0, s.gyro[1] / 16.0, s.gyro[2] / 16.0);
                    canvas.printf("Raw: %d %d %d\n", s.gyro[0], s.gyro[1], s.gyro[2]);
                    canvas.printf("Accel XYZ (g):\n%+.3f %+.3f %+.3f\n",
                                  s.accel[0] / 8192.0, s.accel[1] / 8192.0, s.accel[2] / 8192.0);
                    canvas.printf("Raw: %d %d %d\n", s.accel[0], s.accel[1], s.accel[2]);
                    canvas.printf("Nominal scaling; uncalibrated.\n");
                }
            } else {
                canvas.printf("Raw sticks LX LY RX RY:\n%u %u %u %u\n",
                              s.sticks[0], s.sticks[1], s.sticks[2], s.sticks[3]);
                canvas.printf("Raw L2:%u R2:%u\n", s.triggers[0], s.triggers[1]);
                if (!s.extended) {
                    canvas.printf("Touch unavailable in basic reports.\n");
                } else if (!s.touches_known) {
                    canvas.printf("Waiting for first touch frame.\n");
                } else {
                    canvas.printf("Touch 1920x942; origin top-left\nX right, Y down\n");
                    for (int i = 0; i < 2; ++i) {
                        const auto& t = s.touches[i];
                        if (t.active)
                            canvas.printf("F%d DOWN ID:%u X:%u Y:%u\n", i + 1, t.id, t.x, t.y);
                        else
                            canvas.printf("F%d --\n", i + 1);
                    }
                }
            }
        }
        canvas.setTextColor(TFT_YELLOW, TFT_BLACK);
        canvas.setCursor(0, 127);
        canvas.printf("GPIO0: next   GPIO35: previous");
    }

public:
    void begin() {
        tft_.init();
        tft_.setRotation(1);  // Landscape: 240 x 135, 40 columns of font 1.
        pinMode(4, OUTPUT);
        digitalWrite(4, HIGH);
        pinMode(0, INPUT_PULLUP);
        // GPIO35 is input-only, with an external pull-up on the T-Display.
        pinMode(35, INPUT);
        for (auto& button : buttons_)
            button.reading = button.stable = digitalRead(button.pin);
        frame_.setColorDepth(8);  // 32.4 KB, rather than a 64.8 KB RGB565 frame.
        buffered_ = frame_.createSprite(240, 135) != nullptr;
        if (!buffered_)
            Serial.println("TFT framebuffer unavailable; using direct drawing.");
    }

    bool poll_buttons() {
        bool changed = false;
        const uint32_t now = millis();
        for (unsigned i = 0; i < 2; ++i) {
            auto& button = buttons_[i];
            const int reading = digitalRead(button.pin);
            if (reading != button.reading) {
                button.reading = reading;
                button.changed_at = now;
            }
            if (reading != button.stable && uint32_t(now - button.changed_at) >= kDebounceMs) {
                button.stable = reading;
                if (reading == LOW) {
                    page_ = (page_ + (i == 0 ? 1 : kPages - 1)) % kPages;
                    changed = true;
                }
            }
        }
        return changed;
    }

    void render(bool connected, bool has_report, const ds4::State& state, float deadzone) {
        if (buffered_) {
            draw(frame_, connected, has_report, state, deadzone);
            frame_.pushSprite(0, 0);
        } else {
            draw(tft_, connected, has_report, state, deadzone);
        }
    }
};
