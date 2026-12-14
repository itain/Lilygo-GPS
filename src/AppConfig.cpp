#include "AppConfig.h"

#include <Preferences.h>

namespace {
constexpr char kConfigNamespace[] = "gpsdisp";
constexpr uint8_t kConfigVersion = 1;
constexpr int16_t kMinUtcOffsetMinutes = -12 * 60;
constexpr int16_t kMaxUtcOffsetMinutes = 14 * 60;
constexpr int16_t kMaxDeclinationTenths = 1800;
constexpr uint8_t kMinBrightnessPercent = 5;
}

bool loadAppConfig(AppConfig &config) {
  Preferences preferences;
  if (!preferences.begin(kConfigNamespace, true)) return false;

  if (preferences.getUChar("version", 0) == kConfigVersion) {
    config.utcOffsetMinutes = preferences.getShort("utcmin", 0);
    config.magneticDeclinationTenths = preferences.getShort("decl10", 0);
    config.timezoneConfigured = preferences.getBool("tzset", false);
    config.imperialUnits = preferences.getBool("imperial", false);
    config.speedDecimals = preferences.getUChar("spddec", 1);
    config.brightnessPercent = preferences.getUChar("bright", 100);

    if (config.utcOffsetMinutes < kMinUtcOffsetMinutes ||
        config.utcOffsetMinutes > kMaxUtcOffsetMinutes) {
      config.utcOffsetMinutes = 0;
      config.timezoneConfigured = false;
    }
    if (config.brightnessPercent < kMinBrightnessPercent ||
        config.brightnessPercent > 100) {
      config.brightnessPercent = 100;
    }
    if (config.speedDecimals > 2) config.speedDecimals = 1;
    if (config.magneticDeclinationTenths < -kMaxDeclinationTenths ||
        config.magneticDeclinationTenths > kMaxDeclinationTenths) {
      config.magneticDeclinationTenths = 0;
    }
  }

  preferences.end();
  return true;
}

bool saveAppConfig(const AppConfig &config) {
  if (config.utcOffsetMinutes < kMinUtcOffsetMinutes ||
      config.utcOffsetMinutes > kMaxUtcOffsetMinutes ||
      config.magneticDeclinationTenths < -kMaxDeclinationTenths ||
      config.magneticDeclinationTenths > kMaxDeclinationTenths ||
      config.speedDecimals > 2 ||
      config.brightnessPercent < kMinBrightnessPercent ||
      config.brightnessPercent > 100) {
    return false;
  }

  Preferences preferences;
  if (!preferences.begin(kConfigNamespace, false)) return false;

  const bool saved =
      preferences.putShort("utcmin", config.utcOffsetMinutes) == sizeof(int16_t) &&
      preferences.putShort("decl10", config.magneticDeclinationTenths) == sizeof(int16_t) &&
      preferences.putBool("tzset", config.timezoneConfigured) == sizeof(bool) &&
      preferences.putBool("imperial", config.imperialUnits) == sizeof(bool) &&
      preferences.putUChar("spddec", config.speedDecimals) == sizeof(uint8_t) &&
      preferences.putUChar("bright", config.brightnessPercent) == sizeof(uint8_t) &&
      preferences.putUChar("version", kConfigVersion) == sizeof(uint8_t);

  preferences.end();
  return saved;
}
