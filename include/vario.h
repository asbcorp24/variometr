#pragma once
#include <cmath>
#include <cstdint>

namespace vario {
inline double altitude(double pressurePa, double qnhHpa) {
  return 44330.0 * (1.0 - std::pow(pressurePa / (qnhHpa * 100.0), 0.1903));
}

class Filter {
 public:
  double qnh = 1013.25;
  double averageSeconds = 10.0;
  double height = 0, velocity = 0, average = 0;

  void reset() {
    count = 0; initialized = false; velocity = average = 0;
    avgCount = avgHead = 0; avgSum = 0;
  }
  bool setQnh(double value) {
    if (!std::isfinite(value) || value < 800 || value > 1100) return false;
    qnh = value;
    reset(); // Never differentiate a change of reference pressure.
    return true;
  }
  bool setAverage(double seconds) {
    if (!std::isfinite(seconds) || seconds < 1 || seconds > 30) return false;
    averageSeconds = seconds;
    avgCount = avgHead = 0; avgSum = average = 0;
    return true;
  }
  bool fresh(uint32_t now) const { return initialized && uint32_t(now - last) <= 500; }
  bool ready(uint32_t now) const { return fresh(now) && count == window; }
  double relative() const { return height - altitude(zeroPressure, qnh); }
  bool zero(uint32_t now) {
    if (!fresh(now)) return false;
    zeroPressure = qnh * 100.0 * std::pow(1.0 - height / 44330.0, 1.0 / 0.1903);
    return true;
  }
  bool update(double pressurePa, uint32_t now) {
    if (!std::isfinite(pressurePa) || pressurePa < 30000 || pressurePa > 110000) {
      reset();
      return false;
    }
    if (initialized && uint32_t(now - last) == 0) return false;
    const double dt = initialized ? uint32_t(now - last) / 1000.0 : 0;
    if (initialized && dt > 0.5) reset();
    const double measured = altitude(pressurePa, qnh);
    if (!initialized) {
      height = measured;
      if (zeroPressure == 0) zeroPressure = pressurePa;
      initialized = true;
    } else {
      height += (1.0 - std::exp(-dt / 0.35)) * (measured - height);
    }
    last = now;
    if (count == window) {
      for (unsigned i = 1; i < window; ++i) { heights[i - 1] = heights[i]; times[i - 1] = times[i]; }
      --count;
    }
    heights[count] = height;
    times[count++] = now;
    if (count == window) {
      double sx = 0, sy = 0, sxx = 0, sxy = 0;
      for (unsigned i = 0; i < count; ++i) {
        const double x = uint32_t(times[i] - times[0]) / 1000.0;
        const double y = heights[i] - heights[0];
        sx += x; sy += y; sxx += x * x; sxy += x * y;
      }
      const double denominator = count * sxx - sx * sx;
      if (denominator <= 0) { reset(); return false; }
      const double slope = (count * sxy - sx * sy) / denominator;
      velocity += (1.0 - std::exp(-dt / 0.3)) * (slope - velocity);
      while (avgCount && (uint32_t(now - avgTimes[avgHead]) >= averageSeconds * 1000.0 || avgCount == avgCapacity)) {
        avgSum -= avgValues[avgHead];
        avgHead = (avgHead + 1) % avgCapacity;
        --avgCount;
      }
      const unsigned tail = (avgHead + avgCount) % avgCapacity;
      avgValues[tail] = velocity; avgTimes[tail] = now;
      avgSum += velocity; ++avgCount;
      average = avgSum / avgCount;
    }
    return true;
  }
 private:
  static constexpr unsigned window = 16;
  double heights[window] = {}, zeroPressure = 0;
  uint32_t times[window] = {}, last = 0;
  unsigned count = 0;
  bool initialized = false;
  static constexpr unsigned avgCapacity = 301;
  double avgValues[avgCapacity] = {}, avgSum = 0;
  uint32_t avgTimes[avgCapacity] = {};
  unsigned avgHead = 0, avgCount = 0;
};

enum class Sound { Silent, Climb, Sink, Alarm };
inline Sound soundMode(double speed, Sound previous) {
  if (!std::isfinite(speed)) return Sound::Silent;
  if (speed <= -10 || (previous == Sound::Alarm && speed < -9.5)) return Sound::Alarm;
  if (speed <= -2 || (previous == Sound::Sink && speed < -1.8)) return Sound::Sink;
  if (speed >= 0.2 || (previous == Sound::Climb && speed > 0.1)) return Sound::Climb;
  return Sound::Silent;
}
struct Volume {
  uint8_t level = 10;
  bool step(int direction) {
    int next=int(level)+direction;
    if(next<0)next=0;
    if(next>10)next=10;
    if(next==level)return false;
    level=uint8_t(next);return true;
  }
  uint16_t duty() const {
    // ledcWriteTone in Arduino ESP32 2.x configures 10-bit PWM. 50% is
    // maximum AC drive; lower pulse widths reduce a passive buzzer's output.
    static const uint16_t widths[]={0,8,16,24,40,64,96,144,208,320,511};
    return widths[level<=10?level:10];
  }
};
constexpr double ClimbSoundLimit = 6.0; // m/s: pitch and cadence saturate above this speed.
struct SoundPattern {
  uint32_t frequency, periodMs, onMs;
  SoundPattern(uint32_t hz=0, uint32_t period=0, uint32_t on=0)
      : frequency(hz), periodMs(period), onMs(on) {}
};
inline SoundPattern soundPattern(double speed, Sound mode) {
  if (!std::isfinite(speed) || mode == Sound::Silent) return {};
  if (mode == Sound::Alarm) return {700, 360, 360};
  if (mode == Sound::Sink) {
    const double v = std::fmax(2.0, std::fmin(10.0, -speed));
    const double fraction = (v - 2.0) / 8.0;
    const uint32_t period = std::lround(800 - fraction * 500);
    return {uint32_t(std::lround(450 - fraction * 200)), period, period / 2};
  }
  // Distinct pitch and cadence changes in the usual 0.2..2 m/s climb range.
  static const double speeds[] = {0.2, 0.5, 1.0, 1.5, 2.0, 3.0, 5.0, ClimbSoundLimit};
  static const uint32_t pitches[] = {880, 1100, 1400, 1700, 2000, 2300, 2700, 3200};
  static const uint32_t periods[] = {900, 700, 500, 360, 260, 220, 180, 140};
  // Quantize to 0.1 m/s to avoid pitch flutter from small pressure fluctuations.
  const double v = std::fmax(0.2, std::fmin(ClimbSoundLimit, std::round(speed * 10.0) / 10.0));
  for (unsigned i = 1; i < 8; ++i) {
    if (v > speeds[i]) continue;
    const double f = (v - speeds[i-1]) / (speeds[i] - speeds[i-1]);
    const uint32_t hz = std::lround(pitches[i-1] + f * (double(pitches[i]) - pitches[i-1]));
    const uint32_t ms = std::lround(periods[i-1] + f * (double(periods[i]) - periods[i-1]));
    return {hz, ms, ms * 45 / 100};
  }
  return {3200, 140, 63};
}
inline uint32_t patternTone(const SoundPattern &p, Sound mode, uint32_t phaseMs) {
  if (!p.periodMs) return 0;
  const uint32_t phase = phaseMs % p.periodMs;
  if (mode == Sound::Alarm) return phase < 180 ? 700 : 1800;
  return phase < p.onMs ? p.frequency : 0;
}
inline uint32_t tone(double speed, Sound mode, uint32_t phaseMs) {
  return patternTone(soundPattern(speed, mode), mode, phaseMs);
}
// Latch pitch and cadence at note boundaries. Never modulo an old elapsed time
// by a newly changing period, and never retune an already sounding note.
class SoundSequencer {
 public:
  Sound mode = Sound::Silent;
  void reset() { mode = Sound::Silent; pattern_ = {}; }
  uint32_t update(double speed, bool enabled, uint32_t now) {
    const Sound next = enabled ? soundMode(speed, mode) : Sound::Silent;
    if (next == Sound::Silent) { reset(); return 0; }
    if (next != mode || uint32_t(now - started_) >= pattern_.periodMs) {
      mode = next; started_ = now; pattern_ = soundPattern(speed, mode);
    }
    return patternTone(pattern_, mode, uint32_t(now - started_));
  }
 private:
  uint32_t started_ = 0;
  SoundPattern pattern_;
};
}
