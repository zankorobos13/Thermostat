#pragma once
#include <Arduino.h>
#include <math.h>

// ESP8266 timer-driven software PWM. For compatible DC electronic switches only.
class PWM {
public:
    explicit PWM(uint8_t pin, bool activeLow = true) : pin_(pin), activeLow_(activeLow) {}
    void begin(uint32_t frequencyHz = 100) {
        digitalWrite(pin_, activeLow_ ? HIGH : LOW);
        pinMode(pin_, OUTPUT);
        analogWriteRange(1000);
        analogWriteFreq(frequencyHz);
        off();
    }
    void setPower(float percent) {
        if (!isfinite(percent)) percent = 0;
        if (percent < 0) percent = 0;
        if (percent > 100) percent = 100;
        const int steps = int(percent * 10.0f + 0.5f);
        if (steps == last_) return;
        if (steps == 0 || steps == 1000) {
            // digitalWrite stops the ESP8266 waveform on this pin.
            digitalWrite(pin_, (steps == 0) == activeLow_ ? HIGH : LOW);
        } else {
            analogWrite(pin_, activeLow_ ? 1000 - steps : steps);
        }
        last_ = steps;
    }
    void off() {
        digitalWrite(pin_, activeLow_ ? HIGH : LOW);
        last_ = 0;
    }
    float power() const { return last_ < 0 ? 0.0f : last_ / 10.0f; }
private:
    uint8_t pin_;
    bool activeLow_;
    int last_ = -1;
};
