#pragma once
#include "i18n.h"
#include <cstdint>
#include <cmath>

namespace battery {
constexpr uint8_t Address = 0x36;
enum class Mode { Demo, Measured, Error, VoltageOnly };
enum class Source { None, INA228, MAX17048 };
inline const char *sourceName(Source source) {
  return source==Source::INA228 ? "INA228" : source==Source::MAX17048 ? "MAX17048" : i18n::tr("НЕТ ДАТЧИКА");
}
struct State {
  Mode mode = Mode::Error;
  Source source = Source::None;
  float gaugePercent = NAN; // Raw MAX17048 SOC for diagnosis; not the displayed estimate.
  float percent = NAN;
  float voltage = NAN;
  bool seen = false;
  uint32_t timestamp = 0;
  bool estimated = false;
  float currentAmps = NAN;
  void missing() { error(); }
  void error() { mode = Mode::Error; percent = voltage = currentAmps = gaugePercent = NAN; }
  static float voltagePercent(float cell) {
    // Approximate resting-voltage curve for ordinary 4.2 V Li-ion, not LiFePO4.
    static const float volts[] = {3.0f,3.3f,3.5f,3.6f,3.7f,3.8f,3.9f,4.0f,4.1f,4.2f};
    static const float soc[] = {0,5,10,20,40,60,75,85,95,100};
    if (!std::isfinite(cell)) return NAN;
    if (cell <= volts[0]) return 0;
    for (unsigned i = 1; i < 10; ++i)
      if (cell <= volts[i]) return soc[i-1] + (cell-volts[i-1])/(volts[i]-volts[i-1])*(soc[i]-soc[i-1]);
    return 100;
  }
  bool updateIna(float volts, float amps, int cells, uint32_t now) {
    seen = true; estimated = true; source = Source::INA228; gaugePercent = NAN;
    if (!std::isfinite(volts) || volts <= 0 || volts > 85) { error(); return false; }
    voltage = volts; currentAmps = amps; timestamp = now; percent = NAN;
    mode = Mode::VoltageOnly;
    if (cells >= 1 && cells <= 6) {
      const float cell = volts / cells;
      if (cell > 4.35f || cell < 2.0f) { error(); return false; }
      percent = voltagePercent(cell); mode = Mode::Measured;
    }
    return true;
  }
  bool update(uint16_t version, uint16_t vcell, uint16_t soc, uint32_t now) {
    source = Source::MAX17048;
    if ((version & 0xfff0) != 0x0010) { error(); return false; }
    seen = true;
    // MAX17048: VCELL 78.125 uV/LSB, SOC 1/256 percent/LSB.
    const float v = vcell * 0.000078125f;
    if (vcell == 0 || vcell == 0xffff || soc == 0xffff || v > 5.0f) {
      error(); return false;
    }
    // The displayed charge always follows measured battery voltage. A stale
    // gauge SOC register must not pin the display at 100% while volts fall.
    const bool ok = updateIna(v, NAN, 1, now); // MAX17048 measures a single cell.
    source = Source::MAX17048;
    if (!ok) return false;
    gaugePercent = soc / 256.0f;
    return true;
  }
  void expire(uint32_t now) {
    if ((mode == Mode::Measured || mode == Mode::VoltageOnly) && uint32_t(now - timestamp) > 3000) error();
  }
};
}
