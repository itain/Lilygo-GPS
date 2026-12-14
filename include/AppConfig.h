#pragma once

#include <stdint.h>

struct AppConfig {
  int16_t utcOffsetMinutes = 0;
  int16_t magneticDeclinationTenths = 0;
  bool timezoneConfigured = false;
  bool imperialUnits = false;
  uint8_t speedDecimals = 1;
  uint8_t brightnessPercent = 100;
};

bool loadAppConfig(AppConfig &config);
bool saveAppConfig(const AppConfig &config);
