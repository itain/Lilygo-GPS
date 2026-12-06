#include "CompassDebug.h"
#include "DebugConfig.h"

#include <Preferences.h>
#include <Wire.h>
#include <math.h>

namespace {
constexpr uint8_t kHmcAddress = 0x1E;
constexpr uint8_t kQmcAddress = 0x0D;
constexpr uint8_t kDetectionAttempts = 40;
constexpr uint32_t kDetectionRetryDelayMs = 50;
constexpr uint32_t kCompassSampleIntervalMs = 100;
constexpr uint32_t kCompassDebugIntervalMs = 1000;
constexpr uint32_t kMinimumCalibrationSamples = 100;
constexpr int32_t kMinimumCalibrationAxisSpan = 400;
constexpr char kCalibrationNamespace[] = "gpsmag";
constexpr uint8_t kCalibrationVersion = 1;
}

bool CompassDebug::begin(TwoWire &wire, int sdaPin, int sclPin) {
  wire_ = &wire;
  wire_->begin(sdaPin, sclPin, 100000);
  loadCalibration();

  for (uint8_t attempt = 0; attempt < kDetectionAttempts; ++attempt) {
    uint8_t hmcId[3] = {};
    if (readRegisters(kHmcAddress, 0x0A, hmcId, sizeof(hmcId)) &&
        hmcId[0] == 'H' && hmcId[1] == '4' && hmcId[2] == '3') {
      chip_ = Chip::Hmc5883l;
      break;
    }

    uint8_t qmcId = 0;
    if (readRegister(kQmcAddress, 0x0D, qmcId) && qmcId == 0xFF) {
      chip_ = Chip::Qmc5883l;
      break;
    }

    if (attempt + 1 < kDetectionAttempts) delay(kDetectionRetryDelayMs);
  }

  if (chip_ == Chip::Hmc5883l) {
    // Eight-sample averaging, 15 Hz output, normal measurement, gain 1.3 G,
    // continuous-conversion mode.
    if (!writeRegister(kHmcAddress, 0x00, 0x70) ||
        !writeRegister(kHmcAddress, 0x01, 0x20) ||
        !writeRegister(kHmcAddress, 0x02, 0x00)) {
      chip_ = Chip::None;
#if DEBUG_COMPASS
      Serial.println("Compass: HMC5883L found, but configuration failed.");
#endif
      return false;
    }
#if DEBUG_COMPASS
    Serial.println("Compass: HMC5883L detected at I2C 0x1E.");
#endif
    return true;
  }

  if (chip_ == Chip::Qmc5883l) {
    if (!writeRegister(kQmcAddress, 0x0B, 0x01) ||
        // Continuous mode, 10 Hz, +/-2 G, 512x oversampling.
        !writeRegister(kQmcAddress, 0x09, 0x01)) {
      chip_ = Chip::None;
#if DEBUG_COMPASS
      Serial.println("Compass: QMC5883L found, but configuration failed.");
#endif
      return false;
    }
#if DEBUG_COMPASS
    Serial.println("Compass: QMC5883L detected at I2C 0x0D.");
#endif
    return true;
  }

#if DEBUG_COMPASS
  Serial.println("Compass: no known HMC5883L/QMC5883L found on I2C.");
#endif
  return false;
}

void CompassDebug::update(uint32_t now) {
  if (chip_ == Chip::None || now - lastSampleMs_ < kCompassSampleIntervalMs) return;
  lastSampleMs_ = now;

  if (!readRaw(rawX_, rawY_, rawZ_)) {
#if DEBUG_COMPASS
    if (now - lastPrintMs_ >= kCompassDebugIntervalMs) {
      lastPrintMs_ = now;
      Serial.println("Compass: raw read failed.");
    }
#endif
    return;
  }

  hasSample_ = true;
  if (calibrating_) {
    if (calibrationSamples_ == 0) {
      minX_ = maxX_ = rawX_;
      minY_ = maxY_ = rawY_;
    } else {
      if (rawX_ < minX_) minX_ = rawX_;
      if (rawX_ > maxX_) maxX_ = rawX_;
      if (rawY_ < minY_) minY_ = rawY_;
      if (rawY_ > maxY_) maxY_ = rawY_;
    }
    ++calibrationSamples_;
  }

  calculateHeading();
#if DEBUG_COMPASS
  if (now - lastPrintMs_ < kCompassDebugIntervalMs) return;
  lastPrintMs_ = now;
  Serial.printf("MAG raw X=%d Y=%d Z=%d", rawX_, rawY_, rawZ_);
  if (calibrationValid_) {
    Serial.printf(" mag_heading=%.1f deg", headingDegrees_);
  } else {
    Serial.print(" heading=uncalibrated");
  }
  if (calibrating_) {
    Serial.printf(" CAL samples=%lu X[%d,%d] Y[%d,%d]",
                  static_cast<unsigned long>(calibrationSamples_),
                  minX_, maxX_, minY_, maxY_);
  }
  Serial.println();
#endif
}

bool CompassDebug::handleSerialCommand(char command) {
#if !DEBUG_COMPASS
  (void)command;
  return true;
#else
  if (command == '\r' || command == '\n' || command == ' ' || command == '\t') {
    return true;
  }

  if (command == 'c' || command == 'C') {
    if (!startCalibration()) {
#if DEBUG_COMPASS
      Serial.println("Compass not detected; calibration unavailable.");
#endif
    } else {
#if DEBUG_COMPASS
      Serial.println("Compass calibration started. Keep it level; slowly rotate a full 360 degrees, then send 's'.");
#endif
    }
    return true;
  }

  if (command == 's' || command == 'S') {
    const CalibrationResult result = finishCalibration();
#if DEBUG_COMPASS
    if (result == CalibrationResult::NotRunning) {
      Serial.println("No calibration is running. Send 'c' to start one.");
    } else if (result == CalibrationResult::InsufficientRotation) {
      Serial.printf("Calibration rejected: samples=%lu X span=%ld Y span=%ld. Rotate farther and try again.\r\n",
                    static_cast<unsigned long>(calibrationSamples_),
                    static_cast<long>(static_cast<int32_t>(maxX_) - minX_),
                    static_cast<long>(static_cast<int32_t>(maxY_) - minY_));
    } else if (result == CalibrationResult::StorageError) {
      Serial.println("Compass calibration could not be saved to NVS.");
    } else {
      Serial.printf("Compass calibration saved: X offset=%.1f scale=%.3f, Y offset=%.1f scale=%.3f.\r\n",
                    offsetX_, scaleX_, offsetY_, scaleY_);
    }
#endif
    return true;
  }

  if (command == 'x' || command == 'X') {
    cancelCalibration();
#if DEBUG_COMPASS
    Serial.println("Compass calibration cancelled.");
#endif
    return true;
  }

  if (command == '?') {
    Serial.println("Compass commands: c=start level 360-degree calibration, s=save, x=cancel.");
    return true;
  }
  return false;
#endif
}

bool CompassDebug::startCalibration() {
  if (chip_ == Chip::None) return false;
  calibrating_ = true;
  calibrationSamples_ = 0;
  return true;
}

CompassDebug::CalibrationResult CompassDebug::finishCalibration() {
  if (!calibrating_) return CalibrationResult::NotRunning;
  calibrating_ = false;

  const int32_t spanX = static_cast<int32_t>(maxX_) - minX_;
  const int32_t spanY = static_cast<int32_t>(maxY_) - minY_;
  if (calibrationSamples_ < kMinimumCalibrationSamples ||
      spanX < kMinimumCalibrationAxisSpan ||
      spanY < kMinimumCalibrationAxisSpan) {
    return CalibrationResult::InsufficientRotation;
  }

  offsetX_ = (static_cast<float>(minX_) + maxX_) * 0.5f;
  offsetY_ = (static_cast<float>(minY_) + maxY_) * 0.5f;
  const float meanRadius = (spanX + spanY) * 0.25f;
  scaleX_ = meanRadius / (spanX * 0.5f);
  scaleY_ = meanRadius / (spanY * 0.5f);
  if (!saveCalibration()) return CalibrationResult::StorageError;

  calibrationValid_ = true;
  calculateHeading();
  return CalibrationResult::Saved;
}

void CompassDebug::cancelCalibration() {
  calibrating_ = false;
}

void CompassDebug::loadCalibration() {
  Preferences preferences;
  if (!preferences.begin(kCalibrationNamespace, true)) return;
  if (preferences.getUChar("version", 0) == kCalibrationVersion &&
      preferences.getBool("valid", false)) {
    offsetX_ = preferences.getFloat("offsetX", 0.0f);
    offsetY_ = preferences.getFloat("offsetY", 0.0f);
    scaleX_ = preferences.getFloat("scaleX", 1.0f);
    scaleY_ = preferences.getFloat("scaleY", 1.0f);
    calibrationValid_ = scaleX_ > 0.0f && scaleX_ < 10.0f &&
                        scaleY_ > 0.0f && scaleY_ < 10.0f;
  }
  preferences.end();
#if DEBUG_COMPASS
  Serial.println(calibrationValid_ ? "Compass calibration loaded from NVS."
                                  : "No saved compass calibration.");
#endif
}

bool CompassDebug::saveCalibration() {
  Preferences preferences;
  if (!preferences.begin(kCalibrationNamespace, false)) return false;
  const bool saved =
      preferences.putFloat("offsetX", offsetX_) == sizeof(float) &&
      preferences.putFloat("offsetY", offsetY_) == sizeof(float) &&
      preferences.putFloat("scaleX", scaleX_) == sizeof(float) &&
      preferences.putFloat("scaleY", scaleY_) == sizeof(float) &&
      preferences.putBool("valid", true) == sizeof(bool) &&
      preferences.putUChar("version", kCalibrationVersion) == sizeof(uint8_t);
  preferences.end();
  return saved;
}

void CompassDebug::calculateHeading() {
  if (!calibrationValid_) return;
  const float x = (rawX_ - offsetX_) * scaleX_;
  const float y = (rawY_ - offsetY_) * scaleY_;
  // Assumes sensor +X points forward and +Y points right when the unit is
  // installed. We can adjust this mapping after observing the BN-880 axes.
  headingDegrees_ = atan2f(-y, x) * 180.0f / PI +
                    static_cast<float>(COMPASS_HEADING_OFFSET_DEG);
  while (headingDegrees_ < 0.0f) headingDegrees_ += 360.0f;
  while (headingDegrees_ >= 360.0f) headingDegrees_ -= 360.0f;
}

bool CompassDebug::readRaw(int16_t &x, int16_t &y, int16_t &z) {
  uint8_t bytes[6] = {};
  const uint8_t address = chip_ == Chip::Hmc5883l ? kHmcAddress : kQmcAddress;
  const uint8_t firstReg = chip_ == Chip::Hmc5883l ? 0x03 : 0x00;
  if (!readRegisters(address, firstReg, bytes, sizeof(bytes))) return false;

  if (chip_ == Chip::Hmc5883l) {
    // HMC register order is X, Z, Y; values are signed big-endian.
    x = static_cast<int16_t>((static_cast<uint16_t>(bytes[0]) << 8) | bytes[1]);
    z = static_cast<int16_t>((static_cast<uint16_t>(bytes[2]) << 8) | bytes[3]);
    y = static_cast<int16_t>((static_cast<uint16_t>(bytes[4]) << 8) | bytes[5]);
  } else {
    // QMC register order is X, Y, Z; values are signed little-endian.
    x = static_cast<int16_t>((static_cast<uint16_t>(bytes[1]) << 8) | bytes[0]);
    y = static_cast<int16_t>((static_cast<uint16_t>(bytes[3]) << 8) | bytes[2]);
    z = static_cast<int16_t>((static_cast<uint16_t>(bytes[5]) << 8) | bytes[4]);
  }
  return true;
}

bool CompassDebug::readRegister(uint8_t address, uint8_t reg, uint8_t &value) {
  return readRegisters(address, reg, &value, 1);
}

bool CompassDebug::writeRegister(uint8_t address, uint8_t reg, uint8_t value) {
  if (!wire_) return false;
  wire_->beginTransmission(address);
  wire_->write(reg);
  wire_->write(value);
  return wire_->endTransmission() == 0;
}

bool CompassDebug::readRegisters(uint8_t address, uint8_t firstReg,
                                uint8_t *data, size_t length) {
  if (!wire_) return false;
  wire_->beginTransmission(address);
  wire_->write(firstReg);
  if (wire_->endTransmission(false) != 0) return false;

  const size_t received = wire_->requestFrom(address, length, true);
  if (received != length) {
    while (wire_->available()) wire_->read();
    return false;
  }
  for (size_t i = 0; i < length; ++i) data[i] = wire_->read();
  return true;
}
