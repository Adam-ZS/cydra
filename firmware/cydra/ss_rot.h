#pragma once

// Pure rotation / RNG helpers for the rotating ASCII screensaver.
// Kept free of Arduino dependencies so the same header compiles on the host.

#include <stdint.h>

namespace ss_rot {

constexpr uint32_t kRotateMs = 15000UL;
constexpr uint8_t kSceneCount = 6;
constexpr uint8_t kNoScene = 0xFF;

inline uint32_t seed(uint32_t a, uint32_t b) {
  uint32_t x = a ^ (b * 0x9E3779B9u) ^ 0xA5A5F00Du;
  x ^= x >> 16;
  x *= 0x7FEB352Du;
  x ^= x >> 15;
  x *= 0x846CA68Bu;
  x ^= x >> 16;
  return x ? x : 1u;
}

// xorshift32; state must never be zero.
inline uint32_t next(uint32_t &s) {
  if (!s) s = 1u;
  s ^= s << 13;
  s ^= s >> 17;
  s ^= s << 5;
  return s;
}

// Uniform pick over [0, kSceneCount) that never repeats prev.
inline uint8_t pick(uint32_t &s, uint8_t prev) {
  if (prev >= kSceneCount) return (uint8_t)(next(s) % kSceneCount);
  uint32_t r = next(s) % (uint32_t)(kSceneCount - 1);
  if (r >= prev) r++;
  return (uint8_t)r;
}

inline bool due(uint32_t sceneStart, uint32_t now) {
  return (uint32_t)(now - sceneStart) >= kRotateMs;
}

// Advances the rotation anchor by whole periods so the 15 s cadence stays
// aligned even when a tick arrives late; never moves past now.
inline uint32_t advanceStart(uint32_t sceneStart, uint32_t now) {
  uint32_t elapsed = (uint32_t)(now - sceneStart);
  uint32_t periods = elapsed / kRotateMs;
  if (!periods) return sceneStart;
  return sceneStart + periods * kRotateMs;
}

}  // namespace ss_rot
