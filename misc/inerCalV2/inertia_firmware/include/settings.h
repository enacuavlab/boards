#pragma once
#include "model.h"
#include <Arduino.h>
#include <Preferences.h>
#include <cmath>
class Storage {
public:
  Settings settings;
  String ssid, password;
  void begin() {
    Preferences p;
    p.begin("instrument", true);
    Settings s;
    if (p.getBytesLength("settings") == sizeof(s)) {
      p.getBytes("settings", &s, sizeof(s));
      s.calibratedAt[31] = 0;
      bool valid = s.version == 1 && std::isfinite(s.batteryDividerRatio) &&
                   s.batteryDividerRatio >= 1 && s.batteryDividerRatio <= 10;
      valid &= s.sampleRate == 52 || s.sampleRate == 104 || s.sampleRate == 208;
      valid &= s.gyroRangeDps == 250 || s.gyroRangeDps == 500 || s.gyroRangeDps == 1000 ||
               s.gyroRangeDps == 2000;
      float norm = 0;
      for (int i = 0; i < 3; i++) {
        valid &= std::isfinite(s.gyroBias[i]) && std::isfinite(s.accelOffset[i]) &&
                 std::isfinite(s.accelScale[i]) && s.accelScale[i] > 0.5f &&
                 s.accelScale[i] < 1.5f && std::isfinite(s.vertical[i]);
        norm += s.vertical[i] * s.vertical[i];
      }
      if (s.verticalValid)
        valid &= norm > 0.99f && norm < 1.01f;
      if (valid)
        settings = s;
    }
    p.end();
    loadWifi();
  }
  bool save(const Settings &s) {
    Preferences p;
    if (!p.begin("instrument", false))
      return false;
    bool ok = p.putBytes("settings", &s, sizeof(s)) == sizeof(s);
    p.end();
    if (ok)
      settings = s;
    return ok;
  }
  bool saveWifi(const String &s, const String &pass) {
    // A single versioned blob avoids a partially updated SSID/password pair.
    struct Credentials {
      uint32_t version = 1;
      char ssid[33];
      char pass[65];
    } c = {};
    s.toCharArray(c.ssid, sizeof(c.ssid));
    pass.toCharArray(c.pass, sizeof(c.pass));
    Preferences p;
    if (!p.begin("wifi", false))
      return false;
    bool ok = p.putBytes("credentials", &c, sizeof(c)) == sizeof(c);
    p.end();
    if (ok) {
      ssid = s;
      password = pass;
    }
    return ok;
  }
  void loadWifi() {
    struct Credentials {
      uint32_t version = 1;
      char ssid[33];
      char pass[65];
    } c = {};
    Preferences p;
    p.begin("wifi", true);
    if (p.getBytesLength("credentials") == sizeof(c)) {
      p.getBytes("credentials", &c, sizeof(c));
      c.ssid[32] = 0;
      c.pass[64] = 0;
      if (c.version == 1) {
        ssid = c.ssid;
        password = c.pass;
      }
    }
    p.end();
  }
  void clearWifi() {
    Preferences p;
    p.begin("wifi", false);
    p.clear();
    p.end();
    ssid = "";
    password = "";
  }
};
