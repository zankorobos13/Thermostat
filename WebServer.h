#pragma once
#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <LittleFS.h>
#include <math.h>
#include <stdlib.h>
#include <errno.h>

// Shared API types. All temperatures and gains use decimal numbers.
struct ThermostatConfig {
    bool manualMode = false;
    uint8_t wires = 2;
    float setpoint = 40.0f, kp = 3.0f, ki = 0.06f, kd = 10.0f, manual = 0.0f;
};
struct ThermostatStatus {
    float temperature = NAN, power = 0.0f;
    bool running = false, sensorOk = false;
    const char* fault = nullptr;  // Static string, owned by controller.
    uint8_t sensorFault = 0;
    bool tuning = false;
    const char* tuneMessage = "Не запущена";
};

enum class ThermostatCommand { Start, Stop, ResetFault, AutoTune };

class WebServer {
public:
    using StatusFn = ThermostatStatus (*)();
    using ConfigFn = const char* (*)(const ThermostatConfig&);
    using CommandFn = const char* (*)(ThermostatCommand, float);
    WebServer(const ThermostatConfig& config, StatusFn status,
              ConfigFn apply, CommandFn command)
        : server_(80), config_(config), status_(status), apply_(apply), command_(command) {}

    bool begin(const char* ssid, const char* password) {
        if (!LittleFS.exists("/index.html")) return false;
        WiFi.persistent(false);
        WiFi.mode(WIFI_AP);
        if (!WiFi.softAP(ssid, password)) return false;
        server_.collectHeaders("X-Thermostat");
        server_.on("/", HTTP_GET, [this]() { page(); });
        server_.on("/index.html", HTTP_GET, [this]() { page(); });
        server_.on("/api/status", HTTP_GET, [this]() { sendStatus(); });
        server_.on("/api/config", HTTP_GET, [this]() { sendJson(200, configJson()); });
        server_.on("/api/config", HTTP_POST, [this]() { setConfig(); });
        server_.on("/api/start", HTTP_POST, [this]() { command(ThermostatCommand::Start); });
        server_.on("/api/stop", HTTP_POST, [this]() { command(ThermostatCommand::Stop); });
        server_.on("/api/reset-fault", HTTP_POST, [this]() { command(ThermostatCommand::ResetFault); });
        server_.on("/api/autotune", HTTP_POST, [this]() {
            if (!authorizedPost()) return;
            float power;
            if (!parse("power", 1, 30, power)) { error(400, "Мощность теста 1–30% "); return; }
            if (const char* reason = command_(ThermostatCommand::AutoTune, power)) { error(409, reason); return; }
            sendStatus();
        });
        server_.onNotFound([this]() { error(404, "Маршрут не найден"); });
        server_.begin();
        ready_ = true;
        return true;
    }
    void update() { if (ready_) server_.handleClient(); }

private:
    ESP8266WebServer server_;
    const ThermostatConfig& config_;
    StatusFn status_;
    ConfigFn apply_;
    CommandFn command_;
    bool ready_ = false;

    void sendJson(int code, const String& body) {
        server_.sendHeader("Cache-Control", "no-store");
        server_.send(code, "application/json; charset=utf-8", body);
    }
    void error(int code, const char* message) {
        // All messages passed here are controlled static strings without JSON metacharacters.
        String body = F("{\"ok\":false,\"error\":\""); body += message; body += F("\"}");
        sendJson(code, body);
    }
    bool authorizedPost() {
        // Blocks ordinary cross-origin HTML form submissions; not authentication.
        if (server_.header("X-Thermostat") != "1") {
            error(403, "Отсутствует заголовок X-Thermostat"); return false;
        }
        return true;
    }
    void page() {
        File file = LittleFS.open("/index.html", "r");
        if (!file) { error(503, "index.html отсутствует"); return; }
        server_.sendHeader("Cache-Control", "no-store");
        server_.streamFile(file, "text/html; charset=utf-8");
        file.close();
    }
    static String number(float x) { return isfinite(x) ? String(x, 6) : String("null"); }
    String configJson() const {
        String j; j.reserve(180);
        j = F("{\"mode\":\""); j += config_.manualMode ? "manual" : "pid";
        j += F("\",\"setpoint\":"); j += number(config_.setpoint);
        j += F(",\"kp\":"); j += number(config_.kp);
        j += F(",\"ki\":"); j += number(config_.ki);
        j += F(",\"kd\":"); j += number(config_.kd);
        j += F(",\"wires\":"); j += String(config_.wires);
        j += F(",\"manual\":"); j += number(config_.manual); j += '}';
        return j;
    }
    void sendStatus() {
        ThermostatStatus s = status_();
        String j; j.reserve(400);
        j = F("{\"temperature\":"); j += number(s.temperature);
        j += F(",\"power\":"); j += number(s.power);
        j += F(",\"running\":"); j += s.running ? "true" : "false";
        j += F(",\"sensorOk\":"); j += s.sensorOk ? "true" : "false";
        j += F(",\"sensorFault\":"); j += String(s.sensorFault);
        j += F(",\"fault\":");
        if (s.fault) { j += '"'; j += s.fault; j += '"'; } else j += F("null");
        j += F(",\"tuning\":"); j += s.tuning ? "true" : "false";
        j += F(",\"tuneMessage\":\""); j += s.tuneMessage; j += '"';
        j += F(",\"config\":"); j += configJson(); j += '}';
        sendJson(200, j);
    }
    bool parse(const char* key, float lo, float hi, float& out) {
        if (!server_.hasArg(key)) return false;
        String arg = server_.arg(key);
        if (arg.length() == 0 || arg.length() > 32) return false;
        const char* begin = arg.c_str(); char* end = nullptr; errno = 0;
        float value = strtof(begin, &end);
        if (end == begin || *end != '\0' || errno == ERANGE || !isfinite(value) || value < lo || value > hi) return false;
        out = value; return true;
    }
    void setConfig() {
        if (!authorizedPost()) return;
        ThermostatConfig next = config_;
        String mode = server_.arg("mode");
        if (mode != "pid" && mode != "manual") { error(400, "Некорректный режим"); return; }
        next.manualMode = mode == "manual";
        String wires = server_.arg("wires");
        if (wires != "2" && wires != "3" && wires != "4") { error(400, "Выберите 2, 3 или 4 провода"); return; }
        next.wires = wires.toInt();
        if (!parse("setpoint", 25, 150, next.setpoint) || !parse("kp", 0, 100, next.kp) ||
            !parse("ki", 0, 10, next.ki) || !parse("kd", 0, 1000, next.kd) ||
            !parse("manual", 0, 100, next.manual)) {
            error(400, "Некорректные параметры или диапазон"); return;
        }
        if (const char* reason = apply_(next)) { error(409, reason); return; }
        sendStatus();
    }
    void command(ThermostatCommand cmd) {
        if (!authorizedPost()) return;
        if (const char* reason = command_(cmd, 0)) { error(409, reason); return; }
        sendStatus();
    }
};
