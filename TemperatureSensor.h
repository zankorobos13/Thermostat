#pragma once
#include <Arduino.h>
#include <Adafruit_MAX31865.h>
#include <math.h>

// One measurement per interval; Adafruit readRTD() blocks for ~75 ms.
class TemperatureSensor {
public:
    TemperatureSensor(uint8_t cs, float nominal = 100.0f,
                      float reference = 430.0f, uint32_t intervalMs = 250)
        : device_(cs), nominal_(nominal), reference_(reference), interval_(intervalMs) {}

    bool begin(uint8_t wires = 2) {
        if (wires != 2 && wires != 3 && wires != 4) return false;
        initialized_ = device_.begin(wires == 3 ? MAX31865_3WIRE : wires == 4 ? MAX31865_4WIRE : MAX31865_2WIRE);
        temperature_ = NAN; fault_ = 0;
        if (initialized_) {
            device_.enable50Hz(true);
            device_.setThresholds(0x0000, 0xFFFF);
        }
        attempted_ = false;
        valid_ = false;
        return initialized_;
    }

    // Returns true only when a new measurement was attempted.
    bool update(uint32_t now) {
        if (!initialized_ || (attempted_ && uint32_t(now - started_) < interval_)) return false;
        attempted_ = true;
        started_ = now;
        const uint16_t raw = device_.readRTD();
        fault_ = device_.readFault(MAX31865_FAULT_NONE);
        const float resistance = raw * reference_ / 32768.0f;
        const float t = device_.calculateTemperature(raw, nominal_, reference_);
        // Independent plausibility check also catches common SPI disconnect patterns.
        valid_ = !fault_ && raw > 0 && raw < 32767 &&
                 isfinite(t) && resistance > nominal_ * 0.7f &&
                 resistance < nominal_ * 2.3f && t >= -50.0f && t <= 300.0f;
        temperature_ = valid_ ? t : NAN;
        sampled_ = millis();
        return true;
    }

    bool healthy(uint32_t now, uint32_t maxAgeMs = 1500) const {
        return initialized_ && valid_ && uint32_t(now - sampled_) <= maxAgeMs;
    }
    float temperature() const { return temperature_; }
    uint8_t faultCode() const { return fault_; }
    uint32_t sampledAt() const { return sampled_; }

private:
    Adafruit_MAX31865 device_;
    float nominal_, reference_;
    uint32_t interval_, started_ = 0, sampled_ = 0;
    bool initialized_ = false, attempted_ = false, valid_ = false;
    float temperature_ = NAN;
    uint8_t fault_ = 0;
};
