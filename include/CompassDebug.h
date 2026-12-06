#pragma once

#include <Arduino.h>
#include <Wire.h>

// Diagnostic-only magnetometer reader for BN-880 bring-up. It detects the
// common HMC5883L and QMC5883L addresses and prints chip identity/raw axes.
class CompassDebug {
 public:
  enum class CalibrationResult : uint8_t {
    Saved,
    NotRunning,
    InsufficientRotation,
    StorageError
  };

  bool begin(TwoWire &wire, int sdaPin, int sclPin);
  void update(uint32_t now);
  bool handleSerialCommand(char command);
  bool startCalibration();
  CalibrationResult finishCalibration();
  void cancelCalibration();
  bool isDetected() const { return chip_ != Chip::None; }
  bool isCalibrating() const { return calibrating_; }
  uint32_t calibrationSamples() const { return calibrationSamples_; }
  bool headingValid() const {
    return chip_ != Chip::None && hasSample_ && calibrationValid_;
  }
  float headingDegrees() const { return headingDegrees_; }
  bool calibrationValid() const { return calibrationValid_; }

 private:
  enum class Chip : uint8_t { None, Hmc5883l, Qmc5883l };

  TwoWire *wire_ = nullptr;
  Chip chip_ = Chip::None;
  uint32_t lastSampleMs_ = 0;
  uint32_t lastPrintMs_ = 0;
  bool hasSample_ = false;
  bool calibrationValid_ = false;
  bool calibrating_ = false;
  int16_t rawX_ = 0;
  int16_t rawY_ = 0;
  int16_t rawZ_ = 0;
  float offsetX_ = 0.0f;
  float offsetY_ = 0.0f;
  float scaleX_ = 1.0f;
  float scaleY_ = 1.0f;
  float headingDegrees_ = 0.0f;
  int16_t minX_ = 0;
  int16_t maxX_ = 0;
  int16_t minY_ = 0;
  int16_t maxY_ = 0;
  uint32_t calibrationSamples_ = 0;

  bool readRegister(uint8_t address, uint8_t reg, uint8_t &value);
  bool writeRegister(uint8_t address, uint8_t reg, uint8_t value);
  bool readRegisters(uint8_t address, uint8_t firstReg, uint8_t *data,
                    size_t length);
  bool readRaw(int16_t &x, int16_t &y, int16_t &z);
  void loadCalibration();
  bool saveCalibration();
  void calculateHeading();
};
