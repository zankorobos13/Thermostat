#ifndef PWM_H
#define PWM_H

class PWM {
private:
    uint32_t period_us;        
    uint8_t  pin;
    uint32_t prev_us;          
    uint32_t high_us;          
    bool high_phase;

public:
    PWM(uint32_t period_ms, uint8_t pin) {
        this->period_us = period_ms * 1000UL;
        this->pin = pin;
        this->prev_us = micros();
        this->high_us = 0;
        this->high_phase = false;
        pinMode(pin, OUTPUT);
        digitalWrite(pin, LOW);
    }

    void Handle(int duty_cycle) {
        if (duty_cycle <= 0) {
            digitalWrite(pin, HIGH);
            high_phase = false;
            return;
        }
        if (duty_cycle >= 100) {
            digitalWrite(pin, LOW);
            high_phase = false;
            return;
        }

        uint32_t new_high_us = (period_us / 100UL) * duty_cycle
                             + ((period_us % 100UL) * duty_cycle) / 100UL;

        uint32_t now = micros();

        if (!high_phase) {
            if ((uint32_t)(now - prev_us) >= period_us) {
                prev_us += period_us;     
                high_us = new_high_us;
                digitalWrite(pin, LOW);
                high_phase = true;
            }
        } else {
            if ((uint32_t)(now - prev_us) >= high_us) {
                digitalWrite(pin, HIGH);
                high_phase = false;
            }
        }
    }
};

#endif