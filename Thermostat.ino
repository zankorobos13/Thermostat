#include "TemperatureSensor.h"
#include "PID.h"
#include "AutoTune.h"
#include "PWM.h"
#include "WebServer.h"
#include "SettingsStorage.h"

// Prototype limits only. Set them for the actual heater and installation.
constexpr uint8_t SENSOR_CS = 4, HEATER_PIN = 5;
constexpr uint32_t PID_INTERVAL = 500, MAX_CONTROL_GAP = 1500;
constexpr float MAX_TEMP = 160.0f, RESET_TEMP = 150.0f;
constexpr char AP_NAME[] = "Thermostat";
constexpr char AP_PASSWORD[] = "ChangeMe-8266"; // Change before use.

TemperatureSensor sensor(SENSOR_CS, 100.0f, 430.0f, 250);
PID pid;
AutoTune tuner;
PWM pwm(HEATER_PIN, false);
ThermostatConfig config;
ThermostatStatus status;
uint32_t lastPID = 0, lastLoop = 0;
bool controlStarted = false, webReady = false, settingsInvalid = false;

void stopHeat() {
    tuner.cancel("Калибровка остановлена");
    pwm.off();
    status.power = 0;
    status.running = false;
    pid.reset();
    controlStarted = false;
}
void trip(const char* reason) {
    stopHeat();
    if (!status.fault) status.fault = reason;
}
void checkSafety(uint32_t now) {
    status.sensorOk = sensor.healthy(now);
    status.temperature = status.sensorOk ? sensor.temperature() : NAN;
    status.sensorFault = sensor.faultCode();
    if (!status.sensorOk) trip("Ошибка датчика или устаревшие данные");
    else if (status.temperature >= MAX_TEMP) trip("Перегрев");
}
void checkGap(uint32_t now) {
    if (status.running && uint32_t(now - lastLoop) > MAX_CONTROL_GAP) trip("Задержка цикла управления");
}
ThermostatStatus getStatus() {
    checkGap(millis());
    checkSafety(millis());
    status.tuning = tuner.active(); status.tuneMessage = tuner.message;
    return status;
}
const char* applyConfig(const ThermostatConfig& next) {
    checkGap(millis()); checkSafety(millis());
    if (tuner.active()) return "Калибровка выполняется";
    if (status.running && config.manualMode != next.manualMode) return "Остановите нагрев перед сменой режима";
    const bool gainsChanged = config.kp != next.kp || config.ki != next.ki || config.kd != next.kd;
    const bool modeChanged = config.manualMode != next.manualMode;
    const bool wiresChanged = config.wires != next.wires;
    if (status.running && (wiresChanged || gainsChanged || settingsInvalid)) return "Остановите нагрев перед сохранением PID или схемы датчика";
    if (wiresChanged || gainsChanged || settingsInvalid) {
        pwm.off();
        if (!SettingsStorage::save(next)) return "Ошибка сохранения настроек";
        settingsInvalid=false;
    }
    config = next;
    if (wiresChanged) {
        stopHeat();
        if (sensor.begin(config.wires)) sensor.update(millis());
        checkSafety(millis());
    }
    pid.configure(config.kp, config.ki, config.kd);
    if (gainsChanged || modeChanged) {
        pid.reset(); controlStarted = false;
        pwm.off(); status.power = 0;
    }
    // A lower setpoint removes power immediately if already above it.
    if (status.running && !config.manualMode && status.temperature >= config.setpoint) {
        pwm.off(); status.power = 0;
    }
    if (status.running && config.manualMode) {
        pwm.setPower(config.manual); status.power = pwm.power();
    }
    return nullptr;
}
const char* handleCommand(ThermostatCommand cmd, float testPower) {
    if (cmd == ThermostatCommand::Stop) { stopHeat(); return nullptr; }
    checkGap(millis()); checkSafety(millis());
    if (cmd == ThermostatCommand::ResetFault) {
        if (settingsInvalid) return "Сохраните корректные настройки перед сбросом аварии";
        if (!webReady || !status.sensorOk || status.temperature >= RESET_TEMP) return "Причина аварии не устранена";
        stopHeat(); status.fault = nullptr; return nullptr;
    }
    if (!webReady || status.fault || !status.sensorOk || status.temperature >= MAX_TEMP) return "Запуск запрещён";
    if (tuner.active()) return "Калибровка выполняется";
    if (cmd == ThermostatCommand::AutoTune) {
        if (status.running || config.manualMode) return "Остановите нагрев и выберите PID";
        if (!tuner.start(millis(), status.temperature, config.setpoint - 5, testPower)) return "Недостаточный температурный запас для теста";
        status.running = true; return nullptr;
    }
    if (!status.running) { pid.reset(); controlStarted = false; status.running = true; }
    return nullptr;
}
WebServer web(config, getStatus, applyConfig, handleCommand);

void updateControl() {
    uint32_t now = millis();
    checkGap(now);
    // Check stale data before a new sample can hide the interruption.
    checkSafety(now);
    sensor.update(now);
    now = millis();
    checkGap(now); checkSafety(now);
    if (status.running && !status.fault) {
        if (tuner.active()) {
            pwm.setPower(tuner.update(now, status.temperature));
            if (!tuner.active()) {
                if (tuner.phase == AutoTune::Done) {
                    pwm.off(); status.power=0;
                    ThermostatConfig next=config;
                    next.kp=tuner.kp; next.ki=tuner.ki; next.kd=tuner.kd;
                    if (SettingsStorage::save(next)) {
                        config=next;
                        pid.configure(config.kp, config.ki, config.kd);
                    } else {
                        tuner.phase=AutoTune::Failed;
                        tuner.message="Ошибка сохранения PID; прежние коэффициенты сохранены";
                    }
                }
                stopHeat();
            }
        } else if (config.manualMode) pwm.setPower(config.manual);
        else if (!controlStarted || uint32_t(now - lastPID) >= PID_INTERVAL) {
            float dt = controlStarted ? uint32_t(now - lastPID) * 0.001f : PID_INTERVAL * 0.001f;
            if (dt > MAX_CONTROL_GAP * 0.001f) trip("Задержка ПИД-регулятора");
            else {
                pwm.setPower(pid.update(config.setpoint, status.temperature, dt));
                lastPID = now; controlStarted = true;
            }
        }
        status.power = pwm.power();
    } else { pwm.off(); status.power = 0; }
    lastLoop = now;
}
void setup() {
    pwm.begin(100); // Active HIGH; verify switch compatibility before connecting load.
    Serial.begin(74880);
    LittleFSConfig fsConfig;
    fsConfig.setAutoFormat(false);
    LittleFS.setConfig(fsConfig);
    const bool fsReady=LittleFS.begin();
    if (!fsReady) trip("Ошибка LittleFS");
    else if (SettingsStorage::load(config)==SettingsStorage::Invalid) { settingsInvalid=true; trip("Повреждены сохранённые настройки"); }
    pid.configure(config.kp, config.ki, config.kd);
    if (sensor.begin(config.wires)) sensor.update(millis());
    checkSafety(millis());
    webReady = fsReady && web.begin(AP_NAME, AP_PASSWORD);
    if (!webReady) trip("Ошибка точки доступа или LittleFS");
    else { Serial.print("Web: http://"); Serial.println(WiFi.softAPIP()); }
    lastLoop = millis();
}
void loop() {
    updateControl();
    web.update();
    updateControl();
    yield();
}
