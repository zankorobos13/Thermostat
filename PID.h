#pragma once
#include <math.h>

// Power in percent, temperature in degrees Celsius, dt in seconds.
class PID {
public:
    void configure(float kp, float ki, float kd) {
        kp_ = kp; ki_ = ki; kd_ = kd;
    }
    void reset() {
        integral_ = derivative_ = previous_ = 0.0f;
        initialized_ = false;
    }
    float update(float setpoint, float temperature, float dt) {
        if (!isfinite(setpoint) || !isfinite(temperature) || !isfinite(dt) || dt <= 0.0f) {
            reset(); return 0.0f;
        }
        const float error = setpoint - temperature;
        const float p = kp_ * error;
        const float slope = initialized_ ? (temperature - previous_) / dt : 0.0f;
        previous_ = temperature;
        initialized_ = true;
        // First-order low-pass on measured temperature derivative (tau = 1 s).
        derivative_ += dt / (1.0f + dt) * (slope - derivative_);
        const float d = -kd_ * derivative_;
        const float candidate = clamp(integral_ + ki_ * error * dt, 0.0f, 100.0f);
        // Conditional integration with partial step at saturation boundary.
        // Allow unwinding, but do not integrate farther into saturation.
        const float base = p + d;
        const float oldOutput = base + integral_;
        if (error > 0.0f && oldOutput < 100.0f)
            integral_ = clamp(candidate, integral_, clamp(100.0f - base, integral_, 100.0f));
        else if (error < 0.0f && oldOutput > 0.0f)
            integral_ = clamp(candidate, clamp(-base, 0.0f, integral_), integral_);
        return clamp(p + integral_ + d, 0.0f, 100.0f);
    }
private:
    static float clamp(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }
    float kp_ = 0, ki_ = 0, kd_ = 0;
    float integral_ = 0, derivative_ = 0, previous_ = 0;
    bool initialized_ = false;
};
