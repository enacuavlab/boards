#pragma once
#include "model.h"
namespace servo {
struct Saved {
 uint32_t magic, version;
 int32_t pulse, frequency, m1, m2;
 int64_t sleepUs;
 uint32_t checksum;
};
inline uint32_t checksum(const Saved &r) {
 uint32_t h = 2166136261u;
 const uint64_t values[] = {r.magic, r.version, uint32_t(r.pulse),
   uint32_t(r.frequency), uint32_t(r.m1), uint32_t(r.m2), uint64_t(r.sleepUs)};
 for (auto v : values) {
   for (int i = 0; i < 8; ++i) { h = (h ^ uint8_t(v)) * 16777619u; v >>= 8; }
 }
 return h;
}
inline State restore(const Saved &r, bool deepSleep, int64_t nowUs) {
 State s;
 if (!deepSleep || r.magic != 0x53525632 || r.version != 1 ||
     r.checksum != checksum(r) || nowUs < r.sleepUs ||
     nowUs - r.sleepUs >= 3600000000LL) return s;
 s.pulse = r.pulse; s.frequency = r.frequency; s.m1 = r.m1; s.m2 = r.m2;
 return valid(s) ? s : State{};
}
struct Waveform { uint32_t period, pulse; };
inline Waveform waveform(const State &s) {
 const uint32_t period = (1000000u + s.frequency / 2) / s.frequency;
 return {period, uint32_t(s.pulse) < period ? uint32_t(s.pulse) : period};
}
}
