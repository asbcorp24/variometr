#include "i18n.h"
#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_BMP280.h>
#include <Adafruit_BME280.h>
#include "diagnostic_display.h"
#include <Preferences.h>
#include <Bounce2.h>
#include <cstdlib>
#include "rtc_clock.h"
#include "flight_journal.h"
#include "flight_autostart.h"
#include "power_monitor.h"
#include "hardware_config.h"
#include <Adafruit_QMC5883P.h>
constexpr uint8_t SDA_PIN = 21, SCL_PIN = 22, BUZZER_PIN = 14;
constexpr bool SOUND_ENABLED_ON_BOOT = true;
constexpr uint8_t HMC_SDA_PIN = 16, HMC_SCL_PIN = 17;
TwoWire magnetWire(1);
bool magnetBusReady = false;
Adafruit_BMP280 bmp;
Adafruit_BME280 bme;
enum class Barometer { None, BMP, BME };
Barometer barometer = Barometer::None;
bool streaming = true, pwmAttached = false;
bool bmiReady = false;
constexpr uint8_t BMI_ADDRESS = 0x69;
bool hmcReady = false;
constexpr uint8_t HMC_ADDRESS = 0x1E;
bool qmcReady = false;
constexpr uint8_t QMC_ADDRESS = 0x0D;
bool qmcPReady = false;
constexpr uint8_t QMCP_ADDRESS = 0x2C;
Adafruit_QMC5883P qmcP;
int soundStep = -1;
uint32_t soundTime = 0, sampleTime = 0;
vario::Filter flight;
Preferences settings;
bool settingsReady = false;
bool audioEnabled = SOUND_ENABLED_ON_BOOT;
vario::Volume audioVolume;
bool volumeDirty = false;
uint32_t volumeChangedAt = 0;
uint8_t currentPage = 0; // 0 variometer, 1 compass, 2 diagnostics, 3 flight journal.
compass::Heading magneticHeading;
uint32_t compassTime = 0;
uint8_t baroAddress = 0;
uint32_t baroTime = 0, displayTime = 0;
uint32_t playingFrequency = 0;
vario::SoundSequencer audioSequence;
float currentPressure = NAN, currentTemperature = NAN;
// BACK/UP use internal pullups; DOWN/OK require external 10k pullups to 3V3.
constexpr uint8_t buttonPins[5] = {32, 33, 34, 35, 5};
Bounce2::Button buttonInput[5];
buttons::Gestures buttonState[5];
buttons::Menu menu;
char menuNotice[100] = {};
int geometryRotation = -1;
battery::State batteryState;
uint32_t batteryTime = 0;
DeviceClock deviceClock;
FlightJournal journal;
flightlog::AutoStart autoStart;
PowerMonitor powerMonitor;
int batteryCells = BATTERY_DEFAULT_CELLS;
size_t journalIndex = 0;

bool readBytes(uint8_t address, uint8_t reg, uint8_t *data, size_t count, TwoWire &bus = Wire) {
  bus.beginTransmission(address);
  bus.write(reg);
  if (bus.endTransmission(false) != 0) return false;
  if (bus.requestFrom(address, count) != count) return false;
  for (size_t i = 0; i < count; ++i) data[i] = bus.read();
  return true;
}

void batteryTick(uint32_t now, bool force = false) {
  batteryState.expire(now);
  if (!force && uint32_t(now - batteryTime) < 1000) return;
  batteryTime = now;
  const auto previous = batteryState.mode;
  const auto previousSource = batteryState.source;
  static uint32_t lastBatteryLog = 0;
  powerMonitor.read(batteryState, batteryCells);
  if (force || previous != batteryState.mode || previousSource != batteryState.source ||
      (streaming && uint32_t(now-lastBatteryLog)>=10000)) {
    lastBatteryLog = now;
    Serial.printf("Battery: source=%s mode=%u voltage=%.3fV percent=%.1f estimated current=%.3fA cells=%d rawGaugeSOC=%.1f\n",
      battery::sourceName(batteryState.source), unsigned(batteryState.mode), batteryState.voltage,
      batteryState.percent, batteryState.currentAmps, batteryCells, batteryState.gaugePercent);
  }
}
bool writeRegister(uint8_t address, uint8_t reg, uint8_t value, TwoWire &bus = Wire) {
  bus.beginTransmission(address);
  bus.write(reg);
  bus.write(value);
  return bus.endTransmission() == 0;
}

void scanOneBus(TwoWire &bus, const char *label) {
  Serial.printf("\nI2C scan %s (ACK does not identify a chip):\n", label);
  unsigned found = 0;
  for (uint8_t address = 8; address < 120; ++address) {
    bus.beginTransmission(address);
    if (bus.endTransmission() == 0) {
      Serial.printf("  0x%02X\n", address);
      ++found;
    }
  }
  Serial.printf("Devices: %u\n", found);
}

void scanBus() {
  scanOneBus(Wire, "main SDA=21 SCL=22");
  if (magnetBusReady) scanOneBus(magnetWire, "magnetometer SDA=16 SCL=17");
  else Serial.println("Magnetometer I2C bus unavailable");
}

void detectBarometer() {
  flight.reset();
  screen::set(screen::Baro, i18n::tr("НЕ НАСТРОЕН"));
  barometer = Barometer::None;
  for (uint8_t address : {uint8_t(0x76), uint8_t(0x77)}) {
    uint8_t id = 0;
    if (!readBytes(address, 0xD0, &id, 1)) continue;
    Serial.printf("Barometer at 0x%02X: chip ID 0x%02X\n", address, id);
    if (id == 0x60 && bme.begin(address, &Wire)) {
      bme.setSampling(Adafruit_BME280::MODE_NORMAL, Adafruit_BME280::SAMPLING_X2,
                      Adafruit_BME280::SAMPLING_X16, Adafruit_BME280::SAMPLING_X1,
                      Adafruit_BME280::FILTER_OFF, Adafruit_BME280::STANDBY_MS_0_5);
      baroAddress = address;
      barometer = Barometer::BME;
      Serial.println("BME280 initialized");
      return;
    }
    if (id == 0x58 && bmp.begin(address, id)) {
      bmp.setSampling(Adafruit_BMP280::MODE_NORMAL, Adafruit_BMP280::SAMPLING_X2,
                      Adafruit_BMP280::SAMPLING_X16, Adafruit_BMP280::FILTER_OFF,
                      Adafruit_BMP280::STANDBY_MS_1);
      baroAddress = address;
      barometer = Barometer::BMP;
      Serial.println("BMP280 initialized");
      return;
    }
  }
  Serial.println("No supported barometer initialized");
}

void detectMotion() {
  screen::set(screen::Accel, i18n::tr("НЕ НАСТРОЕН"));
  screen::set(screen::Gyro, i18n::tr("НЕ НАСТРОЕН"));
  // Never configure address 0x68: it is reserved for the connected RTC.
  bmiReady = false;
  Wire.beginTransmission(BMI_ADDRESS);
  if (Wire.endTransmission() != 0) {
    Serial.println("BMI160 absent at 0x69. Connect SDO/SA0 and CS/CSB to 3V3; RTC uses 0x68.");
    return;
  }
  uint8_t id = 0;
  if (!readBytes(BMI_ADDRESS, 0x00, &id, 1)) {
    Serial.println("BMI160 chip ID read failed");
    return;
  }
  Serial.printf("BMI160 CHIP_ID = 0x%02X (expected 0xD1)\n", id);
  if (id != 0xD1) {
    Serial.println("Unknown chip: configuration skipped");
    return;
  }
  // Normal mode: accelerometer needs up to 3.8 ms, gyro up to 80 ms.
  if (!writeRegister(BMI_ADDRESS, 0x7E, 0x11)) {
    Serial.println("BMI160 accelerometer startup failed");
    return;
  }
  delay(10);
  if (!writeRegister(BMI_ADDRESS, 0x7E, 0x15)) {
    Serial.println("BMI160 gyroscope startup failed");
    return;
  }
  delay(100);
  uint8_t pmu = 0, error = 0;
  if (!readBytes(BMI_ADDRESS, 0x03, &pmu, 1) ||
      !readBytes(BMI_ADDRESS, 0x02, &error, 1)) {
    Serial.println("BMI160 status read failed");
    return;
  }
  Serial.printf("BMI160 PMU_STATUS=0x%02X ERR_REG=0x%02X\n", pmu, error);
  bmiReady = (pmu & 0x3C) == 0x14 && error == 0;
  Serial.println(bmiReady ? "BMI160 initialized; raw accel/gyro stream enabled. No built-in compass."
                         : "BMI160 not ready; check power, wiring and status registers");
}

void printMotion() {
  if (!bmiReady) return;
  screen::set(screen::Accel, i18n::tr("НЕТ ДАННЫХ"));
  screen::set(screen::Gyro, i18n::tr("НЕТ ДАННЫХ"));
  uint8_t status = 0, data[12];
  if (!readBytes(BMI_ADDRESS, 0x1B, &status, 1)) {
    Serial.println("BMI160 status read failed");
    return;
  }
  if ((status & 0xC0) != 0xC0) {
    Serial.println("BMI160: waiting for fresh accel/gyro data");
    return;
  }
  // Burst from 0x0C: gyro XYZ followed by accelerometer XYZ, little endian.
  if (!readBytes(BMI_ADDRESS, 0x0C, data, sizeof(data))) {
    Serial.println("BMI160 data read failed");
    return;
  }
  int values[6];
  for (size_t i = 0; i < 6; ++i) {
    const uint16_t raw = uint16_t(data[2 * i]) | (uint16_t(data[2 * i + 1]) << 8);
    values[i] = raw >= 0x8000 ? int(raw) - 65536 : int(raw);
  }
  Serial.printf("BMI160 raw: accel XYZ=[%d, %d, %d]; gyro XYZ=[%d, %d, %d]\n",
                values[3], values[4], values[5], values[0], values[1], values[2]);
  screen::set(screen::Accel, "%d %d %d", values[3], values[4], values[5]);
  screen::set(screen::Gyro, "%d %d %d", values[0], values[1], values[2]);
}
void printQmc() {
  uint8_t status = 0, data[6];
  if (!readBytes(QMC_ADDRESS, 0x06, &status, 1, magnetWire)) {
    Serial.println("QMC5883L status read failed");
    return;
  }
  if (!(status & 0x07)) {
    Serial.println("QMC5883L: waiting for fresh magnetic data");
    return;
  }
  // Read all XYZ bytes to clear DRDY/DOR; overflow clears when the field returns in range.
  if (!readBytes(QMC_ADDRESS, 0x00, data, sizeof(data), magnetWire)) {
    Serial.println("QMC5883L data read failed");
    return;
  }
  if (status & 0x02) {
    Serial.println("QMC5883L overflow: move away from magnets and steel");
    screen::set(screen::Magnetic, i18n::tr("QMC ПЕРЕПОЛНЕНИЕ"));
    return;
  }
  int values[3];
  for (size_t i = 0; i < 3; ++i) {
    const uint16_t raw = uint16_t(data[2 * i]) | (uint16_t(data[2 * i + 1]) << 8);
    values[i] = raw >= 0x8000 ? int(raw) - 65536 : int(raw);
  }
  Serial.printf("QMC5883L raw: magnetic XYZ=[%d, %d, %d]%s\n",
                values[0], values[1], values[2],
                (status & 0x04) ? " (older samples skipped by 1 Hz diagnostics)" : "");
  screen::set(screen::Magnetic, "%d %d %d", values[0], values[1], values[2]);
}
bool detectQmc() {
  magnetWire.beginTransmission(QMC_ADDRESS);
  if (magnetWire.endTransmission() != 0) return false;
  uint8_t id = 0;
  if (!readBytes(QMC_ADDRESS, 0x0D, &id, 1, magnetWire)) {
    Serial.println("QMC5883L ID read failed");
    return false;
  }
  Serial.printf("QMC5883L candidate at 0x0D: CHIP_ID=0x%02X (expected 0xFF)\n", id);
  if (id != 0xFF) {
    Serial.println("Unknown chip at 0x0D; QMC configuration skipped");
    return false;
  }
  if (!writeRegister(QMC_ADDRESS, 0x0A, 0x80, magnetWire)) {
    Serial.println("QMC5883L reset failed");
    return false;
  }
  delay(10);
  // QST: set/reset period 1, interrupt disabled, OSR=512, +/-8 G, 50 Hz, continuous.
  if (!writeRegister(QMC_ADDRESS, 0x0B, 0x01, magnetWire) ||
      !writeRegister(QMC_ADDRESS, 0x0A, 0x01, magnetWire) ||
      !writeRegister(QMC_ADDRESS, 0x09, 0x15, magnetWire)) {
    Serial.println("QMC5883L configuration write failed");
    return false;
  }
  uint8_t config[3];
  if (!readBytes(QMC_ADDRESS, 0x09, config, sizeof(config), magnetWire) ||
      config[0] != 0x15 || config[1] != 0x01 || config[2] != 0x01) {
    Serial.println("QMC5883L configuration verification failed");
    return false;
  }
  qmcReady = true;
  Serial.println("QMC5883L-compatible device initialized; raw magnetic XYZ enabled (uncalibrated)");
  return true;
}

bool detectQmcP() {
  qmcPReady = false;
  magnetWire.beginTransmission(QMCP_ADDRESS);
  if (magnetWire.endTransmission() != 0) return false;
  uint8_t id = 0;
  if (!readBytes(QMCP_ADDRESS, 0x00, &id, 1, magnetWire)) {
    Serial.println("QMC5883P: chip ID read failed");
    return false;
  }
  Serial.printf(
    "QMC5883P candidate at 0x2C: CHIP_ID=0x%02X (expected 0x80)\n",
    id
  );

  if (id != 0x80) {
    Serial.println("Unknown chip at 0x2C; configuration skipped");
    return false;
  }

  if (!qmcP.begin(QMCP_ADDRESS, &magnetWire)) {
    Serial.println("QMC5883P: begin failed");
    return false;
  }
  // Настраиваем датчик в остановленном состоянии.
  qmcP.setMode(QMC5883P_MODE_SUSPEND);
  qmcP.setODR(QMC5883P_ODR_50HZ);
  qmcP.setOSR(QMC5883P_OSR_8);
  qmcP.setDSR(QMC5883P_DSR_1);
  qmcP.setRange(QMC5883P_RANGE_8G);
  qmcP.setSetResetMode(QMC5883P_SETRESET_ON);
  qmcP.setMode(QMC5883P_MODE_CONTINUOUS);
  delay(30);
  // Проверяем чтение регистров и применённые настройки.
  uint8_t config[2] = {};
  if (!readBytes(QMCP_ADDRESS, QMC5883P_REG_CONTROL1,
                 config, sizeof(config), magnetWire)) {
    Serial.println("QMC5883P: configuration read failed");
    return false;
  }
  Serial.printf("QMC5883P: CTRL1=0x%02X CTRL2=0x%02X\n",
                config[0], config[1]);
  // Verify the same successful burst read: CTRL1 = continuous/50Hz/OSR8/DSR1,
  // CTRL2 low nibble = +/-8G with set/reset enabled. Do not trust a getter
  // that cannot report an I2C failure (zero can look like a valid setting).
  if (config[0] != 0x07 || (config[1] & 0xCF) != 0x08) {
    Serial.println("QMC5883P: configuration verification failed");
    return false;
  }
  qmcPReady = true;
  Serial.println("QMC5883P initialized: 0x2C, 50 Hz, +/-8 G");
  return true;
}

enum class QmcPRead {
  NoData,
  Ok,
  Overflow,
  Error
};

QmcPRead readQmcP(int16_t &x, int16_t &y, int16_t &z) {
  if (!qmcPReady) return QmcPRead::Error;
  uint8_t status = 0;
  if (!readBytes(QMCP_ADDRESS, QMC5883P_REG_STATUS,
                 &status, 1, magnetWire)) {
    return QmcPRead::Error;
  }
  const bool overflow = (status & 0x02) != 0;
  if (!(status & 0x01) && !overflow) {
    return QmcPRead::NoData;
  }
  // Читаем весь блок XYZ, в том числе при переполнении.
  if (!qmcP.getRawMagnetic(&x, &y, &z)) {
    return QmcPRead::Error;
  }
  if (overflow) return QmcPRead::Overflow;
  return QmcPRead::Ok;
}

void printQmcP() {
  int16_t x = 0, y = 0, z = 0;
  const QmcPRead result = readQmcP(x, y, z);
  switch (result) {
    case QmcPRead::Ok:
      Serial.printf("QMC5883P raw: magnetic XYZ=[%d, %d, %d]\n",
                    int(x), int(y), int(z));
      screen::set(screen::Magnetic, "%d %d %d",
                  int(x), int(y), int(z));
      break;
    case QmcPRead::NoData:
      Serial.println("QMC5883P: waiting for fresh magnetic data");
      screen::set(screen::Magnetic, i18n::tr("ОЖИДАНИЕ ДАННЫХ"));
      break;
    case QmcPRead::Overflow:
      Serial.println("QMC5883P: overflow; move away from magnets");
      screen::set(screen::Magnetic, i18n::tr("QMCP ПЕРЕПОЛНЕНИЕ"));
      break;
    case QmcPRead::Error:
      Serial.println("QMC5883P: I2C read failed");
      screen::set(screen::Magnetic, i18n::tr("ОШИБКА I2C"));
      break;
  }
}

void detectMagnetometer() {
  magneticHeading.invalidate();
  screen::set(screen::Magnetic, i18n::tr("НЕ НАСТРОЕН"));
  hmcReady = false;
  qmcReady = false;
  qmcPReady = false;
  if (!magnetBusReady) {
    Serial.println("Magnetometer skipped: second I2C bus failed to start");
    return;
  }
  if (detectQmcP()) return;
  if (detectQmc()) return;
  magnetWire.beginTransmission(HMC_ADDRESS);
  if (magnetWire.endTransmission() != 0) {
    Serial.println("No supported magnetometer initialized (QMCP=0x2C, QMC=0x0D, HMC=0x1E); SDA=16 SCL=17");
    return;
  }
  uint8_t id[3];
  if (!readBytes(HMC_ADDRESS, 0x0A, id, sizeof(id), magnetWire)) {
    Serial.println("HMC5883L ID read failed");
    return;
  }
  Serial.printf("HMC5883L ID = %02X %02X %02X (expected 48 34 33 / H43)\n",
                id[0], id[1], id[2]);
  if (id[0] != 0x48 || id[1] != 0x34 || id[2] != 0x33) {
    Serial.println("Unknown magnetometer: configuration skipped");
    return;
  }
  // Honeywell: 8-sample average, 15 Hz, normal bias; +/-1.3 gauss; continuous.
  if (!writeRegister(HMC_ADDRESS, 0x00, 0x70, magnetWire) ||
      !writeRegister(HMC_ADDRESS, 0x01, 0x20, magnetWire) ||
      !writeRegister(HMC_ADDRESS, 0x02, 0x00, magnetWire)) {
    Serial.println("HMC5883L configuration write failed");
    return;
  }
  uint8_t config[3];
  if (!readBytes(HMC_ADDRESS, 0x00, config, sizeof(config), magnetWire) ||
      config[0] != 0x70 || config[1] != 0x20 || (config[2] & 0x03) != 0) {
    Serial.println("HMC5883L configuration verification failed");
    return;
  }
  hmcReady = true;
  Serial.println("HMC5883L initialized; raw magnetic XYZ and uncalibrated XY heading enabled");
}

void printMagnetometer() {
  screen::set(screen::Magnetic,(qmcPReady || qmcReady || hmcReady)? i18n::tr("НЕТ ДАННЫХ"): i18n::tr("НЕ НАСТРОЕН"));
  if (qmcPReady) {
    printQmcP();
    return;
  }
  if (qmcReady) {
    printQmc();
    return;
  }
  if (!hmcReady) return;
  uint8_t status = 0, data[6];
  if (!readBytes(HMC_ADDRESS, 0x09, &status, 1, magnetWire)) {
    Serial.println("HMC5883L status read failed");
    return;
  }
  // Reading all six bytes also releases LOCK after a previously interrupted read.
  if (status & 0x02) {
    const bool recovered = readBytes(HMC_ADDRESS, 0x03, data, sizeof(data), magnetWire);
    Serial.println(recovered ? "HMC5883L lock cleared; waiting for next sample"
                             : "HMC5883L lock recovery failed");
    return;
  }
  if (!(status & 0x01)) {
    Serial.println("HMC5883L: waiting for fresh magnetic data");
    return;
  }
  if (!readBytes(HMC_ADDRESS, 0x03, data, sizeof(data), magnetWire)) {
    Serial.println("HMC5883L data read failed");
    return;
  }
  // Register order is X, Z, Y, with the most significant byte first.
  int values[3];
  for (size_t i = 0; i < 3; ++i) {
    const uint16_t raw = (uint16_t(data[2 * i]) << 8) | data[2 * i + 1];
    values[i] = raw >= 0x8000 ? int(raw) - 65536 : int(raw);
    if (values[i] == -4096) {
      screen::set(screen::Magnetic, i18n::tr("HMC ПЕРЕПОЛНЕНИЕ"));
      Serial.println("HMC5883L overflow: move away from magnets, steel and current-carrying wires");
      return;
    }
  }
  Serial.printf("HMC5883L raw: magnetic XYZ=[%d, %d, %d]\n", values[0], values[2], values[1]);
  screen::set(screen::Magnetic, "%d %d %d", values[0], values[2], values[1]);
}

void compassTick(uint32_t now) {
  if (currentPage != 1 || uint32_t(now - compassTime) < 100) return;
  compassTime = now;
  if (soundStep >= 0 || (!qmcPReady && !qmcReady && !hmcReady)) {
    magneticHeading.invalidate();
    return;
  }
  if (qmcPReady) {
    int16_t x = 0, y = 0, z = 0;
    const QmcPRead result = readQmcP(x, y, z);
    if (result == QmcPRead::Ok) {
      magneticHeading.update(x, y, millis());
    } else if (result != QmcPRead::NoData) {
      magneticHeading.invalidate();
    }
    // При отсутствии нового измерения старый курс
    // устаревает по существующей логике Heading.
    return;
  }
  // Далее существующая обработка QMC5883L / HMC5883L.
  uint8_t status = 0, data[6];
  const uint8_t address = qmcReady ? QMC_ADDRESS : HMC_ADDRESS;
  if (!readBytes(address, qmcReady ? 0x06 : 0x09, &status, 1, magnetWire)) {
    magneticHeading.invalidate(); return;
  }
  if (qmcReady) {
    if (!(status & 0x07)) return; // No new sample: existing heading expires after 500 ms.
  } else if (status & 0x02) {
    readBytes(address, 0x03, data, sizeof(data), magnetWire); // Release HMC LOCK.
    magneticHeading.invalidate(); return;
  } else if (!(status & 0x01)) return;
  if (!readBytes(address, qmcReady ? 0x00 : 0x03, data, sizeof(data), magnetWire) ||
      (qmcReady && (status & 0x02))) {
    magneticHeading.invalidate(); return;
  }
  int values[3];
  for (int i = 0; i < 3; ++i) {
    const uint16_t raw = qmcReady ? uint16_t(data[i * 2]) | (uint16_t(data[i * 2 + 1]) << 8)
                                 : (uint16_t(data[i * 2]) << 8) | data[i * 2 + 1];
    values[i] = raw >= 0x8000 ? int(raw) - 65536 : int(raw);
    if (!qmcReady && values[i] == -4096) { magneticHeading.invalidate(); return; }
  }
  magneticHeading.update(values[0], values[qmcReady ? 1 : 2], millis());
}

void printRtc(bool log = true) {
  if (!deviceClock.read()) {
    screen::set(screen::Rtc, i18n::tr("НЕТ ОТВЕТА ЧАСОВ"));
    if (log) Serial.println("RTC: read or calendar error");
    return;
  }
  const auto local = deviceClock.local(millis());
  screen::set(screen::Rtc, "%04d-%02d-%02d %02d:%02d:%02d%s", local.year, local.month, local.day,
              local.hour, local.minute, local.second, deviceClock.trusted(millis()) ? "" : " !");
  if (log) Serial.printf("RTC local: %04d-%02d-%02d %02d:%02d:%02d, UTC offset=%dmin trusted=%d\n",
    local.year, local.month, local.day, local.hour, local.minute, local.second,
    deviceClock.zoneMinutes, deviceClock.trusted(millis()));
}
void stopSound() {
  playingFrequency = 0;
  audioSequence.reset();
  if (pwmAttached) {
    ledcWriteTone(0, 0);
    ledcDetachPin(BUZZER_PIN);
    pwmAttached = false;
  }
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);
  soundStep = -1;
}

void startSoundTest() {
  audioEnabled = false; stopSound(); flight.reset();
  Serial.println("Sound test: DC HIGH for 400 ms");
  digitalWrite(BUZZER_PIN, HIGH); soundStep = 0; soundTime = millis();
}

void soundTick() {
  if (soundStep < 0 || millis() - soundTime < 400) return;
  soundTime = millis();
  ++soundStep;
  if (soundStep >= 7) {
    stopSound();
    Serial.println("Sound test finished");
  } else if (soundStep % 2 == 1) {
    if (pwmAttached) ledcWriteTone(0, 0);
    else digitalWrite(BUZZER_PIN, LOW);
  } else {
    if (!pwmAttached) {
      pwmAttached = ledcSetup(0, 700, 8) > 0;
      if (pwmAttached) ledcAttachPin(BUZZER_PIN, 0);
    }
    if (!pwmAttached) {
      Serial.println("LEDC attach failed");
      stopSound();
      return;
    }
    const uint32_t frequency = soundStep == 2 ? 700 : soundStep == 4 ? 1400 : 2100;
    ledcWriteTone(0, frequency);
    Serial.printf("Tone: %lu Hz\n", static_cast<unsigned long>(frequency));
  }
}

void help() {
  Serial.println("Buttons: BACK=32 UP=33 DOWN=34 OK=35 STOP=5, active LOW; 34/35 need 10k to 3V3.");
  Serial.println("BACK: page/cancel, hold BACK: sound; OK: select/settings, hold OK: settings.");
  Serial.println("STOP GPIO5: save and finish active flight from any screen; no confirmation.");
  Serial.println("Main screen UP/DOWN: volume 0..100%, saved after 1 second. Menu: normal navigation.");
  Serial.println("UP/DOWN: select/change, hold repeats. Menu zero requires YES + OK.");
  Serial.printf("\nVARIOMETER: barometer 10 Hz, display 5 Hz, sound %s.\n",
                audioEnabled ? "ON" : "MUTED");
  Serial.println("m=toggle vario sound, x=mute, z=zero relative altitude, v=vario/compass/diagnostics/journal, j=journal");
  Serial.println("Journal page: UP/DOWN=browse, OK=start/stop confirmation, hold OK=settings, BACK=next page.");
  Serial.println("q1013.25 + Enter = QNH hPa (800..1100); a10 + Enter = averaging seconds (1..30)");
  Serial.println("s=scan, d=detect sensors, r=RTC, p=toggle Serial telemetry, t=redraw, h=help");
  Serial.println("g=display geometry/next rotation; t=return. Menu: clock/timezone, flight recorder, journal, battery cells.");
  Serial.println("b=short buzzer test (mutes vario); scan/detect/test reset the filter.");
  Serial.println("Climb sound: >=+0.2m/s (off <=+0.1); sink <=-2; alarm <=-10.");
  Serial.println("Compass: uncalibrated XY heading, keep sensor level; no tilt compensation.");
  Serial.println("Flight recorder: auto-start at |v|>=2m/s AND |height change|>=5m; GPIO5 stops; menu also available; CSV in external W25Q256 LittleFS; no horizontal speed/GPS.");
  Serial.println("RTC is stored as UTC after explicit on-device clock setup. Timezone does not alter flight durations.");
}

void drawCurrent(bool force = false) {
  if (geometryRotation >= 0) return;
  if (menu.mode != buttons::Mode::Closed)
    screen::drawMenu(menu, flight.qnh, flight.averageSeconds, audioEnabled, menuNotice, soundStep >= 0,
                     journal, journalIndex, deviceClock, batteryState, force);
  else if (currentPage == 1) screen::drawCompass(magneticHeading, millis(), force);
  else if (currentPage == 2) screen::draw(force);
  else if (currentPage == buttons::JournalPage) screen::drawJournal(journal, journalIndex, deviceClock, menuNotice, force);
  else screen::drawVario(flight, millis(), audioEnabled && audioVolume.level>0, journal, force, audioVolume.level);
  screen::drawBattery(batteryState);
}

void updateBarometer(uint32_t now) {
  if (uint32_t(now - baroTime) < 100) return;
  baroTime = now;
  currentPressure = currentTemperature = NAN;
  bool responds = false;
  if (barometer != Barometer::None) {
    Wire.beginTransmission(baroAddress);
    responds = Wire.endTransmission() == 0;
  }
  if (responds) {
    currentPressure = barometer == Barometer::BMP ? bmp.readPressure() : bme.readPressure();
    currentTemperature = barometer == Barometer::BMP ? bmp.readTemperature() : bme.readTemperature();
  }
  if (!isfinite(currentTemperature)) currentPressure = NAN;
  if (!flight.update(currentPressure, millis())) screen::set(screen::Baro, i18n::tr("НЕТ ДАННЫХ"));
  else screen::set(screen::Baro, i18n::tr("%.2fгПа %.1fC"), currentPressure / 100, currentTemperature);
  const uint32_t sampledAt=millis();
  if(autoStart.update(soundStep<0&&flight.ready(sampledAt),flight.height,flight.velocity,
                      journal.active(),sampledAt)&&journal.ready()){
    autoStart.attempted(sampledAt);
    if(journal.start(sampledAt,deviceClock.utc(sampledAt),deviceClock.trusted(sampledAt),
                     deviceClock.zoneMinutes,flight.qnh,flight.height)){
      journalIndex=0;
      strcpy(menuNotice,i18n::tr("АВТОЗАПИСЬ ПОЛЁТА НАЧАТА"));
      Serial.printf("Flight auto-start: altitude=%.1fm speed=%+.2fm/s\n",flight.height,flight.velocity);
    }else Serial.printf("Flight auto-start failed: %s\n",journal.error());
  }
  journal.sample(millis(), flight.ready(millis()) ? flight.height : NAN,
                 flight.ready(millis()) ? flight.velocity : NAN, currentPressure, batteryState.voltage);
}

void varioSoundTick(uint32_t now) {
  if (soundStep >= 0) return;
  const uint32_t frequency = audioSequence.update(flight.velocity,
                                                  audioEnabled && audioVolume.level>0 && flight.ready(now), now);
  static int appliedVolume=-1;
  if (frequency == playingFrequency && appliedVolume==audioVolume.level) return;
  if (!pwmAttached && frequency) {
    pwmAttached = ledcSetup(0, frequency, 8) > 0;
    if (pwmAttached) ledcAttachPin(BUZZER_PIN, 0);
    else { audioEnabled = false; Serial.println("Audio initialization failed"); return; }
  }
  if(pwmAttached){
    if(frequency!=playingFrequency)ledcWriteTone(0,frequency);
    if(frequency)ledcWrite(0,audioVolume.duty());
  }
  appliedVolume=audioVolume.level;
  playingFrequency = frequency;
}

void settingCommand(char *command) {
  char *end = nullptr;
  const double value = strtod(command + 1, &end);
  while (*end == ' ' || *end == '\t') ++end;
  if (end == command + 1 || *end || !isfinite(value)) {
    Serial.println("Invalid number; examples: q1013.25 or a10 followed by Enter"); return;
  }
  if (command[0] == 'q') {
    if (journal.active()) { Serial.println("Finish the flight before changing QNH"); return; }
    if (!flight.setQnh(value)) { Serial.println("QNH must be 800..1100 hPa"); return; }
    menu.close();
    stopSound();
    const bool saved = settingsReady && settings.putFloat("qnh", value) == sizeof(float);
    Serial.printf("QNH %.2f hPa; filter warming up; %s\n", value, saved ? "saved" : "RAM only");
  } else {
    if (!flight.setAverage(value)) { Serial.println("Averaging must be 1..30 seconds"); return; }
    menu.close();
    const bool saved = settingsReady && settings.putFloat("avg", value) == sizeof(float);
    Serial.printf("Averaging %.1f seconds; %s\n", value, saved ? "saved" : "RAM only");
  }
}

void serialTick() {
  static char command[32] = {};
  static size_t length = 0;
  static bool discard = false;
  while (Serial.available()) {
    const char key = Serial.read();
    if (key == '\r' || key == '\n') {
      if (length && !discard) { command[length] = 0; settingCommand(command); }
      length = 0; discard = false;
      continue;
    }
    if (discard) continue;
    if (length || key == 'q' || key == 'a') {
      if (length >= sizeof(command) - 1) {
        Serial.println("Command too long; discarded until Enter"); discard = true;
      } else command[length++] = key;
      continue;
    }
    switch (key) {
      case 's': stopSound(); flight.reset(); scanBus(); break;
      case 'd': stopSound(); detectBarometer(); detectMotion(); detectMagnetometer(); break;
      case 'r': printRtc(); break;
      case 'p': streaming = !streaming; Serial.println(streaming ? "Serial ON" : "Serial OFF"); break;
      case 'm': audioEnabled = !audioEnabled; stopSound(); Serial.println(audioEnabled ? "Sound ON" : "Muted"); break;
      case 'z': Serial.println(flight.zero(millis()) ? "Relative altitude zeroed" : "Wait for valid pressure"); break;
      case 'v': menu.close(); menuNotice[0] = 0; currentPage = buttons::nextPage(currentPage); drawCurrent(true); break;
      case 'j': menu.close(); menuNotice[0] = 0; currentPage = buttons::JournalPage; journalIndex = 0; drawCurrent(true); break;
      case 'b': startSoundTest(); break;
      case 'x': audioEnabled = false; stopSound(); Serial.println("Muted"); break;
      case 'h': help(); break;
      case 'g':
        geometryRotation = geometryRotation < 0 ? 1 : (geometryRotation + 1) % 4;
        screen::geometryTest(geometryRotation); break;
      case 't':
        if (geometryRotation >= 0) { geometryRotation = -1; screen::endGeometryTest(); }
        drawCurrent(true); break;
    }
  }
}

void buttonsBegin() {
  for (unsigned i = 0; i < 5; ++i) {
    buttonInput[i].attach(buttonPins[i], (i < 2 || i == 4) ? INPUT_PULLUP : INPUT);
    buttonInput[i].interval(30);
    buttonInput[i].setPressedState(LOW);
    buttonState[i].begin(buttonInput[i].isPressed(), millis());
  }
}

void buttonsTick() {
  for (unsigned i = 0; i < 5; ++i) {
    buttonInput[i].update(); // Exactly once per loop, before reading the stable state.
    const auto event = buttonState[i].update(buttonInput[i].isPressed(),
                                            millis(), i == 1 || i == 2);
    if (event == buttons::Event::None) continue;
    if (geometryRotation >= 0 && i != 4) {
      geometryRotation = -1; screen::endGeometryTest(); drawCurrent(true);
      continue;
    }
    menuNotice[0] = 0;
    const auto action = menu.handle(static_cast<buttons::Key>(i), event,
                                    flight.qnh, flight.averageSeconds, currentPage == buttons::JournalPage, currentPage == 0);
    switch (action) {
      case buttons::Action::StopFlight: {
        if (!journal.active()) break;
        const bool ok=journal.stop(millis());
        autoStart.stopped();
        if(geometryRotation>=0){geometryRotation=-1;screen::endGeometryTest();}
        menu.close();currentPage=buttons::JournalPage;journalIndex=0;
        strcpy(menuNotice,ok?i18n::tr("ПОЛЁТ СОХРАНЁН"):i18n::tr("ОШИБКА ЗАВЕРШЕНИЯ ЗАПИСИ"));
        Serial.println(menuNotice);
        break;
      }
      case buttons::Action::StartBuzzerTest: startSoundTest(); break;
      case buttons::Action::StopBuzzerTest: stopSound(); break;
      case buttons::Action::Page: currentPage = buttons::nextPage(currentPage); break;
      case buttons::Action::VolumeUp:
      case buttons::Action::VolumeDown:
        if(audioVolume.step(action==buttons::Action::VolumeUp?1:-1)) {
          volumeDirty=true;volumeChangedAt=millis();
        }
        audioEnabled=audioVolume.level>0;
        Serial.printf("Volume: %u%%\n",unsigned(audioVolume.level)*10);
        break;
      case buttons::Action::ToggleSound:
        audioEnabled = !audioEnabled; stopSound();
        Serial.println(audioEnabled ? "Button: sound ON" : "Button: muted");
        break;
      case buttons::Action::SaveQnh: {
        if (journal.active()) { strcpy(menuNotice,i18n::tr("СНАЧАЛА ЗАВЕРШИТЕ ПОЛЁТ")); break; }
        if (!flight.setQnh(menu.draft)) { strcpy(menuNotice, i18n::tr("ОШИБКА QNH")); break; }
        stopSound();
        const bool saved = settingsReady && settings.putFloat("qnh", flight.qnh) == sizeof(float);
        strcpy(menuNotice, saved ? i18n::tr("QNH СОХРАНЁН. ПРОГРЕВ ФИЛЬТРА.") : i18n::tr("QNH ПРИМЕНЁН, НЕ СОХРАНЁН."));
        Serial.println(menuNotice);
        break;
      }
      case buttons::Action::SaveAverage: {
        if (!flight.setAverage(menu.draft)) { strcpy(menuNotice, i18n::tr("ОШИБКА ПЕРИОДА УСРЕДНЕНИЯ")); break; }
        const bool saved = settingsReady && settings.putFloat("avg", flight.averageSeconds) == sizeof(float);
        strcpy(menuNotice, saved ? i18n::tr("УСРЕДНЕНИЕ СОХРАНЕНО.") : i18n::tr("УСРЕДНЕНИЕ НЕ СОХРАНЕНО."));
        Serial.println(menuNotice);
        break;
      }
      case buttons::Action::Zero:
        strcpy(menuNotice, flight.zero(millis()) ? i18n::tr("ОТНОСИТ. ВЫСОТА ОБНУЛЕНА.") : i18n::tr("НЕТ ДАВЛЕНИЯ. НОЛЬ НЕ ИЗМЕНЁН."));
        Serial.println(menuNotice);
        break;
      case buttons::Action::OpenClock:
        menu.date = deviceClock.available(millis()) ? deviceClock.local(millis()) : calendar::DateTime{};
        break;
      case buttons::Action::SaveClock: {
        if (journal.active()) { strcpy(menuNotice,i18n::tr("СНАЧАЛА ЗАВЕРШИТЕ ПОЛЁТ")); break; }
        if (!settingsReady || settings.putBool("rtcPending",true) != 1) {
          strcpy(menuNotice,i18n::tr("НЕТ ДОСТУПА К НАСТРОЙКАМ")); break;
        }
        deviceClock.formatCertain = false;
        if (!deviceClock.setLocal(menu.date)) {
          strcpy(menuNotice,i18n::tr("ОШИБКА ЗАПИСИ ЧАСОВ")); break;
        }
        if (settings.putBool("rtcUTC",true) != 1 || settings.putBool("rtcPending",false) != 1) {
          strcpy(menuNotice,i18n::tr("ВРЕМЯ НЕ СОХРАНЕНО. ПОВТОРИТЕ")); break;
        }
        deviceClock.formatCertain = true; menu.mode = buttons::Mode::List;
        printRtc(false); strcpy(menuNotice,i18n::tr("ДАТА И ВРЕМЯ СОХРАНЕНЫ"));
        break;
      }
      case buttons::Action::OpenLanguage: menu.draft=int(i18n::language());break;
      case buttons::Action::SaveLanguage: {
        const int chosen=int(menu.draft);
        if(chosen<0||chosen>1||!settingsReady||settings.putInt("lang",chosen)!=sizeof(int)){
          strcpy(menuNotice,i18n::tr("ОШИБКА СОХРАНЕНИЯ ЯЗЫКА"));break;
        }
        i18n::setLanguage(chosen);menu.mode=buttons::Mode::List;
        strcpy(menuNotice,i18n::tr("ЯЗЫК СОХРАНЁН"));drawCurrent(true);break;
      }
      case buttons::Action::OpenTimezone: menu.draft = deviceClock.zoneMinutes; break;
      case buttons::Action::SaveTimezone: {
        const int zone = int(menu.draft);
        if (!calendar::validZone(zone) || !settingsReady || settings.putInt("tzMin",zone) != sizeof(int)) {
          strcpy(menuNotice,i18n::tr("ОШИБКА СОХРАНЕНИЯ ПОЯСА")); break;
        }
        deviceClock.zoneMinutes = zone; menu.mode = buttons::Mode::List;
        printRtc(false); strcpy(menuNotice,i18n::tr("ЧАСОВОЙ ПОЯС СОХРАНЁН")); break;
      }
      case buttons::Action::OpenJournal: currentPage = buttons::JournalPage; journalIndex = 0; break;
      case buttons::Action::JournalNext:
        if (journalIndex + 1 < journal.count()) ++journalIndex;
        break;
      case buttons::Action::JournalPrevious:
        if (journalIndex > 0) --journalIndex;
        break;
      case buttons::Action::ToggleFlight:
        if (journal.active()) {
          const bool ok = journal.stop(millis());
          autoStart.stopped();
          strcpy(menuNotice,ok?i18n::tr("ПОЛЁТ СОХРАНЁН"):i18n::tr("ОШИБКА ЗАВЕРШЕНИЯ ЗАПИСИ"));
          menu.finishFlightDialog(); journalIndex = 0;
        } else if (!flight.ready(millis())) strcpy(menuNotice,i18n::tr("ДОЖДИТЕСЬ ДАННЫХ БАРОМЕТРА"));
        else if (journal.start(millis(),deviceClock.utc(millis()),deviceClock.trusted(millis()),
                              deviceClock.zoneMinutes,flight.qnh,flight.height)) {
          strcpy(menuNotice,i18n::tr("ЗАПИСЬ ПОЛЁТА НАЧАТА")); menu.finishFlightDialog(); journalIndex = 0;
        } else snprintf(menuNotice,sizeof(menuNotice),"%s",journal.error());
        break;
      case buttons::Action::ClearLogs: {
        const bool ok = journal.clear();
        journalIndex = 0;
        snprintf(menuNotice,sizeof(menuNotice),"%s",ok?i18n::tr("ЖУРНАЛ ОЧИЩЕН"):journal.error());
        break;
      }
      case buttons::Action::OpenBatteryCells: menu.draft = batteryCells ? batteryCells : 1; break;
      case buttons::Action::SaveBatteryCells: {
        const int cells = int(menu.draft);
        if (cells < 1 || cells > 6 || !settingsReady || settings.putInt("cells",cells) != sizeof(int)) {
          strcpy(menuNotice,i18n::tr("ОШИБКА СОХРАНЕНИЯ БАТАРЕИ")); break;
        }
        batteryCells = cells; menu.mode = buttons::Mode::List;
        batteryTick(millis(),true); strcpy(menuNotice,i18n::tr("ЧИСЛО ЯЧЕЕК СОХРАНЕНО")); break;
      }
      default: break;
    }
  }
}

void setup() {
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);
  Serial.begin(115200);
  delay(1200);
  settingsReady = settings.begin("variometer", false);
  i18n::setLanguage(settingsReady?settings.getInt("lang",0):0);
  screen::begin();
  if (settingsReady) {
    const int savedVolume=settings.getInt("volume",10);
    audioVolume.level=savedVolume>=0&&savedVolume<=10?uint8_t(savedVolume):10;
    if(audioVolume.level==0)audioEnabled=false;
    flight.setQnh(settings.getFloat("qnh", 1013.25f));
    flight.setAverage(settings.getFloat("avg", 10.0f));
    const int zone = settings.getInt("tzMin",180);
    deviceClock.zoneMinutes = calendar::validZone(zone) ? zone : 180;
    deviceClock.storedUtc = settings.getBool("rtcUTC",false);
    deviceClock.formatCertain = !settings.getBool("rtcPending",false);
    batteryCells = settings.getInt("cells",BATTERY_DEFAULT_CELLS);
    if (batteryCells < 1 || batteryCells > 6) batteryCells = BATTERY_DEFAULT_CELLS;
  }
  Serial.println("\nVARIOMETER hardware diagnostics / ESP32");
  Serial.println("Firmware build: " __DATE__ " " __TIME__);
  Serial.printf("Boot sound setting: %s\n", SOUND_ENABLED_ON_BOOT ? "ON" : "MUTED");
  Serial.println("Required: BMI160 SDO/SA0=3V3, CS/CSB=3V3 (0x69), RTC=0x68, SDA=21 SCL=22.");
  Wire.begin(SDA_PIN, SCL_PIN, 100000);
  Wire.setTimeOut(50);
  magnetBusReady = magnetWire.begin(HMC_SDA_PIN, HMC_SCL_PIN, 100000);
  if (magnetBusReady) magnetWire.setTimeOut(50);
  Serial.println("Magnetometer QMC/HMC uses separate I2C: SDA=16 SCL=17; pins reserved for the sensor.");
  scanBus();
  batteryTick(millis(), true);
  detectBarometer();
  detectMotion();
  detectMagnetometer();
  printRtc();
  help();
  journal.begin();
  buttonsBegin();
  drawCurrent(true);
}

void loop() {
  buttonsTick();
  // Coalesce held-key repeats into one NVS write after the user stops adjusting.
  if(volumeDirty&&uint32_t(millis()-volumeChangedAt)>=1000){
    if(settingsReady&&settings.putInt("volume",audioVolume.level)==sizeof(int))volumeDirty=false;
    else {volumeDirty=false;Serial.println("Volume changed but not saved");}
  }
  serialTick();
  updateBarometer(millis());
  batteryTick(millis());
  journal.tick(millis());
  compassTick(millis());
  soundTick();
  varioSoundTick(millis());
  if (soundStep < 0 && millis() - sampleTime >= 1000) {
    sampleTime = millis();
    if (currentPage == 2 && streaming) { printMotion(); printMagnetometer(); }
    printRtc(false);
    if (streaming) {
      if (flight.ready(millis())) Serial.printf("VARIO alt=%.1fm rel=%.1fm v=%+.2fm/s avg=%+.2fm/s p=%.2fhPa\n",
          flight.height, flight.relative(), flight.velocity, flight.average, currentPressure / 100);
      else Serial.println("VARIO: warming up or missing pressure; sound inhibited");
    }
  }
  screen::set(screen::State, "%s / %s", streaming ? i18n::tr("ПОРТ ВКЛ") : i18n::tr("ПОРТ ВЫКЛ"),
              soundStep >= 0 ? i18n::tr("ТЕСТ ЗВУКА") : (qmcPReady ? "QMC5883P" : qmcReady ? "QMC5883L" : hmcReady ? "HMC5883L" : i18n::tr("НЕТ МАГНИТОМЕТРА")));
  if (millis() - displayTime >= 200) { displayTime = millis(); drawCurrent(); }
  delay(2);
}
