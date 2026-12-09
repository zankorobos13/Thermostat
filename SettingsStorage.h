#pragma once
#include "WebServer.h"
#include <LittleFS.h>
#include <math.h>
#include <stdint.h>

// LittleFS atomic rename preserves the previous record until commit.
class SettingsStorage {
    struct Record { uint32_t magic, version, wires; float kp, ki, kd; uint32_t checksum; };
    static uint32_t hash(const Record& r) {
        const uint8_t* p = reinterpret_cast<const uint8_t*>(&r);
        uint32_t h=2166136261u;
        for (size_t i=0;i<sizeof(Record)-sizeof(uint32_t);++i) h=(h^p[i])*16777619u;
        return h;
    }
    static bool valid(const Record& r) {
        return r.magic==0x5448524Du && r.version==1 && r.checksum==hash(r) &&
            (r.wires==2||r.wires==3||r.wires==4) && isfinite(r.kp)&&r.kp>=0&&r.kp<=100 &&
            isfinite(r.ki)&&r.ki>=0&&r.ki<=10 && isfinite(r.kd)&&r.kd>=0&&r.kd<=1000;
    }
public:
    enum Result { Missing, Loaded, Invalid };
    static Result load(ThermostatConfig& c) {
        if (!LittleFS.exists("/settings.bin")) return Missing;
        File f=LittleFS.open("/settings.bin","r"); Record r{};
        if (!f || f.size()!=sizeof(r) || f.read(reinterpret_cast<uint8_t*>(&r),sizeof(r))!=sizeof(r) || !valid(r)) return Invalid;
        c.wires=r.wires; c.kp=r.kp; c.ki=r.ki; c.kd=r.kd; return Loaded;
    }
    static bool save(const ThermostatConfig& c) {
        Record r{0x5448524Du,1,c.wires,c.kp,c.ki,c.kd,0}; r.checksum=hash(r);
        if (!valid(r)) return false;
        File f=LittleFS.open("/settings.tmp","w");
        if (!f) return false;
        bool ok=f.write(reinterpret_cast<const uint8_t*>(&r),sizeof(r))==sizeof(r);
        f.close();
        File check=LittleFS.open("/settings.tmp","r"); Record readback{};
        ok=ok && check && check.size()==sizeof(r) && check.read(reinterpret_cast<uint8_t*>(&readback),sizeof(r))==sizeof(r) && valid(readback) && readback.checksum==r.checksum;
        check.close();
        if (!ok) { LittleFS.remove("/settings.tmp"); return false; }
        if (!LittleFS.rename("/settings.tmp","/settings.bin")) { LittleFS.remove("/settings.tmp"); return false; }
        return true;
    }
};
