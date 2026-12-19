#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include <TinyGPSPlus.h>
#include "AppConfig.h"
#include "CompassDebug.h"
#include "DebugConfig.h"
#include "SetupPortal.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef GPS_BAUD
#define GPS_BAUD 38400
#endif

#ifndef SETUP_WIFI_WINDOW_SECONDS
#define SETUP_WIFI_WINDOW_SECONDS 300
#endif

namespace {
constexpr int kDisplayWidth = 320;
constexpr int kDisplayHeight = 170;
constexpr int kSpeedRightX = 242;
constexpr int kDisplayPowerPin = 15;
constexpr int kBacklightPin = 38;
constexpr int kPreviewButtonPin = 14;
constexpr int kGpsRxPin = 44;
constexpr int kGpsTxPin = 43;
constexpr int kI2cSdaPin = 18;
constexpr int kI2cSclPin = 17;
constexpr uint32_t kSetupWifiWindowMs =
    static_cast<uint32_t>(SETUP_WIFI_WINDOW_SECONDS) * 1000UL;
constexpr double kMovingSpeedKmph = 2.0;
constexpr uint32_t kFixFreshMs = 5000;
constexpr uint32_t kButtonDebounceMs = 35;
constexpr uint8_t kMaxSatellites = 32;
constexpr size_t kNmeaLineSize = 180;
constexpr uint8_t kCardinalTextSize = 4;
constexpr uint8_t kDiagonalTextSize = 3;
constexpr int kFontCellWidth = 6;
constexpr int kFontCellHeight = 8;
constexpr int kHeadingLabelTop = 1;
constexpr int kHeadingBarHeight = 51;
constexpr int kHeadingBaselineY = 46;
constexpr double kPreviewCourseDegrees = 230.0;

struct Satellite {
  uint8_t id = 0;
  int8_t elevation = 0;
  uint16_t azimuth = 0;
  int8_t signalDbHz = -1;
};

TinyGPSPlus gps;
AppConfig appConfig;
SetupPortal setupPortal;
CompassDebug compassDebug;
Satellite satellites[kMaxSatellites];
uint8_t satelliteCount = 0;
uint8_t satelliteIdsUsed[kMaxSatellites];
uint8_t satelliteUsedCount = 0;
uint8_t satellitesInView = 0;
uint32_t lastGsvMs = 0;
uint32_t lastGsaMs = 0;
char nmeaLine[kNmeaLineSize];
size_t nmeaLineLength = 0;
uint32_t setupWifiStartedMs = 0;
bool previewMode = false;
int previewButtonLastReading = HIGH;
int previewButtonStableState = HIGH;
uint32_t previewButtonChangedAtMs = 0;

Arduino_DataBus *displayBus = new Arduino_ESP32PAR8(
    7 /* DC */, 6 /* CS */, 8 /* WR */, 9 /* RD */,
    39 /* D0 */, 40 /* D1 */, 41 /* D2 */, 42 /* D3 */,
    45 /* D4 */, 46 /* D5 */, 47 /* D6 */, 48 /* D7 */);

Arduino_GFX *displayPanel = new Arduino_ST7789(
    displayBus, 5 /* RST */, 1 /* landscape rotation */, true /* IPS */,
    kDisplayHeight /* panel width before rotation */,
    kDisplayWidth /* panel height before rotation */,
    35 /* column offset 1 */, 0 /* row offset 1 */,
    35 /* column offset 2 */, 0 /* row offset 2 */);

Arduino_Canvas *display =
    new Arduino_Canvas(kDisplayWidth, kDisplayHeight, displayPanel);

bool isSatelliteUsed(uint8_t id) {
  for (uint8_t i = 0; i < satelliteUsedCount; ++i) {
    if (satelliteIdsUsed[i] == id) return true;
  }
  return false;
}

void parseGsv(char **fields, size_t fieldCount) {
  if (fieldCount < 4) return;
  const int messageNumber = atoi(fields[2]);
  satellitesInView = static_cast<uint8_t>(atoi(fields[3]));
  lastGsvMs = millis();
  if (messageNumber == 1) satelliteCount = 0;

  for (size_t i = 4; i + 3 < fieldCount; i += 4) {
    const int id = atoi(fields[i]);
    if (id <= 0 || id > 255) continue;

    uint8_t slot = satelliteCount;
    for (uint8_t j = 0; j < satelliteCount; ++j) {
      if (satellites[j].id == id) {
        slot = j;
        break;
      }
    }
    if (slot >= kMaxSatellites) continue;
    if (slot == satelliteCount) ++satelliteCount;

    satellites[slot].id = static_cast<uint8_t>(id);
    satellites[slot].elevation = static_cast<int8_t>(atoi(fields[i + 1]));
    satellites[slot].azimuth = static_cast<uint16_t>(atoi(fields[i + 2]));
    satellites[slot].signalDbHz = fields[i + 3][0]
                                      ? static_cast<int8_t>(atoi(fields[i + 3]))
                                      : -1;
  }
}

void parseGsa(char **fields, size_t fieldCount) {
  satelliteUsedCount = 0;
  lastGsaMs = millis();
  for (size_t i = 3; i < fieldCount && i < 15; ++i) {
    const int id = atoi(fields[i]);
    if (id <= 0 || id > 255 || satelliteUsedCount >= kMaxSatellites) continue;
    satelliteIdsUsed[satelliteUsedCount++] = static_cast<uint8_t>(id);
  }
}

void parseNmeaLine(char *line) {
  if (line[0] != '$') return;
  char *checksum = strchr(line, '*');
  if (checksum) *checksum = '\0';

  char *fields[24];
  size_t fieldCount = 1;
  fields[0] = line + 1;
  for (char *p = fields[0]; *p; ++p) {
    if (*p == ',') {
      *p = '\0';
      if (fieldCount < sizeof(fields) / sizeof(fields[0])) {
        fields[fieldCount++] = p + 1;
      }
    }
  }

  const size_t typeLength = strlen(fields[0]);
  if (typeLength < 3) return;
  const char *type = fields[0] + typeLength - 3;
  if (strcmp(type, "GSV") == 0) parseGsv(fields, fieldCount);
  if (strcmp(type, "GSA") == 0) parseGsa(fields, fieldCount);
}

void collectNmeaCharacter(char c) {
  if (c == '$') {
    nmeaLineLength = 0;
    nmeaLine[nmeaLineLength++] = c;
    return;
  }
  if (nmeaLineLength == 0) return;

  if (c == '\n') {
    nmeaLine[nmeaLineLength] = '\0';
    parseNmeaLine(nmeaLine);
    nmeaLineLength = 0;
    return;
  }

  if (nmeaLineLength < sizeof(nmeaLine) - 1) {
    nmeaLine[nmeaLineLength++] = c;
  } else {
    nmeaLineLength = 0;
  }
}

bool hasRecentFix() {
  return gps.location.isValid() && gps.location.age() < kFixFreshMs;
}

bool isMoving() {
  return hasRecentFix() && gps.speed.isValid() &&
         gps.speed.age() < kFixFreshMs &&
         gps.speed.kmph() >= kMovingSpeedKmph && gps.course.isValid() &&
         gps.course.age() < kFixFreshMs;
}

void updatePreviewButton() {
  const int reading = digitalRead(kPreviewButtonPin);
  const uint32_t now = millis();
  if (reading != previewButtonLastReading) {
    previewButtonLastReading = reading;
    previewButtonChangedAtMs = now;
  }

  if (now - previewButtonChangedAtMs >= kButtonDebounceMs &&
      reading != previewButtonStableState) {
    previewButtonStableState = reading;
    if (previewButtonStableState == LOW) previewMode = !previewMode;
  }
}

double compassHeadingWithDeclination() {
  double heading = compassDebug.headingDegrees() +
                   appConfig.magneticDeclinationTenths / 10.0;
  while (heading < 0.0) heading += 360.0;
  while (heading >= 360.0) heading -= 360.0;
  return heading;
}

const char *cardinalForBearing(int bearing) {
  static const char *const directions[] = {
      "N", "NE", "E", "SE", "S", "SW", "W", "NW"};
  return directions[((bearing + 22) / 45) % 8];
}

void drawHeadingScale(bool preview) {
  display->fillRect(0, 0, kDisplayWidth, kHeadingBarHeight, RGB565_BLACK);
  const bool moving = !preview && isMoving();
  const bool magneticHeading = !preview && !moving && compassDebug.headingValid();
  const bool headingAvailable = preview || moving || magneticHeading;
  const double course = preview ? kPreviewCourseDegrees
                                : (moving ? gps.course.deg()
                                          : (magneticHeading
                                                 ? compassHeadingWithDeclination()
                                                 : 0.0));
  const uint16_t headingColor = preview || moving
                                    ? RGB565_WHITE
                                    : (magneticHeading ? RGB565_CYAN
                                                       : RGB565_DARKGRAY);
  display->drawFastHLine(8, kHeadingBaselineY, 304, RGB565_DARKSLATEGRAY);
  for (int bearing = 0; bearing < 360; bearing += 15) {
    double delta = bearing - course;
    while (delta < -180.0) delta += 360.0;
    while (delta > 180.0) delta -= 360.0;
    const int x = 160 + static_cast<int>(lround(delta * 2.0));
    if (x < 8 || x > 312) continue;

    const bool major = (bearing % 45) == 0;
    const int tickHeight = major ? 11 : ((bearing % 30) == 0 ? 7 : 4);
    display->drawFastVLine(x, kHeadingBaselineY - tickHeight, tickHeight,
                           major ? headingColor : RGB565_DARKGRAY);
    if (major) {
      const char *label = cardinalForBearing(bearing);
      const size_t labelLength = strlen(label);
      const bool diagonal = labelLength == 2;
      const uint8_t textSize = diagonal ? kDiagonalTextSize : kCardinalTextSize;
      const int labelWidth = labelLength * kFontCellWidth * textSize;
      const int labelTop = kHeadingLabelTop +
                           (kCardinalTextSize - textSize) * kFontCellHeight;
      const int labelLeft = x - labelWidth / 2;
      if (labelLeft < 0 || labelLeft + labelWidth > kDisplayWidth) continue;
      display->setTextSize(textSize);
      display->setTextColor(headingColor);
      display->setCursor(labelLeft, labelTop);
      display->print(label);
    }
  }

  if (headingAvailable) {
    display->fillTriangle(160, kHeadingBaselineY + 4, 155, kHeadingBaselineY - 5,
                          165, kHeadingBaselineY - 5, headingColor);
  }
}

void drawSatelliteIcon(int x, int y, uint16_t color) {
  display->fillCircle(x, y, 3, color);
  display->drawLine(x - 3, y + 2, x - 8, y + 7, color);
  display->drawLine(x + 3, y - 2, x + 8, y - 7, color);
  display->drawLine(x - 8, y + 7, x - 11, y + 4, color);
  display->drawLine(x + 8, y - 7, x + 11, y - 4, color);
}

void applyBrightness() {
  const int pwm = (static_cast<int>(appConfig.brightnessPercent) * 255 + 50) / 100;
  analogWrite(kBacklightPin, pwm);
}

void formatDisplayClock(char *buffer, size_t bufferSize, uint8_t utcHour,
                        uint8_t utcMinute) {
  int minuteOfDay = static_cast<int>(utcHour) * 60 + utcMinute;
  if (appConfig.timezoneConfigured) minuteOfDay += appConfig.utcOffsetMinutes;
  minuteOfDay = (minuteOfDay % (24 * 60) + (24 * 60)) % (24 * 60);
  snprintf(buffer, bufferSize, "%02d:%02d", minuteOfDay / 60, minuteOfDay % 60);
}

void drawWifiConnectionInfo() {
  if (!setupPortal.isActive()) return;

  display->fillRect(0, 138, kDisplayWidth, 32, RGB565_BLACK);
  display->setTextSize(1);
  display->setTextColor(RGB565_CYAN);
  if (setupPortal.hasClient()) {
    display->setCursor(8, 152);
    display->print("Phone connected - http://192.168.4.1");
    return;
  }

  constexpr size_t kMaxLineChars = (kDisplayWidth - 8) / kFontCellWidth;
  constexpr size_t kPasswordPrefixLength = sizeof("PW: ") - 1;
  constexpr size_t kPasswordLineChars = kMaxLineChars - kPasswordPrefixLength;
  const size_t ssidLength = strlen(kSetupWifiSsid);
  const bool hasPassword = kSetupWifiPassword && kSetupWifiPassword[0] != '\0';
  if (!hasPassword) {
    display->setCursor(8, 162);
    display->printf("SSID: %s", kSetupWifiSsid);
    return;
  }

  const size_t passwordLength = strlen(kSetupWifiPassword);
  const size_t combinedLength = strlen("SSID: ") + ssidLength +
                                strlen("  PW: ") + passwordLength;
  if (combinedLength <= kMaxLineChars) {
    display->setCursor(8, 162);
    display->printf("SSID: %s  PW: %s", kSetupWifiSsid, kSetupWifiPassword);
    return;
  }

  const bool passwordNeedsTwoLines = passwordLength > kPasswordLineChars;
  const int ssidY = passwordNeedsTwoLines ? 146 : 154;
  display->setCursor(8, ssidY);
  display->printf("SSID: %.32s", kSetupWifiSsid);
  display->setCursor(8, ssidY + 8);
  display->printf("PW: %.*s", static_cast<int>(kPasswordLineChars),
                  kSetupWifiPassword);
  if (passwordNeedsTwoLines) {
    display->setCursor(8, ssidY + 16);
    display->print(kSetupWifiPassword + kPasswordLineChars);
  }
}

uint32_t satellitesUsed() {
  if (gps.satellites.isValid() && gps.satellites.age() < kFixFreshMs) {
    return gps.satellites.value();
  }
  if (lastGsaMs && millis() - lastGsaMs < kFixFreshMs) return satelliteUsedCount;
  return 0;
}

void drawDrivingScreen(bool preview) {
  display->fillScreen(RGB565_BLACK);
  drawHeadingScale(preview);

  const uint32_t used = satellitesUsed();
  drawSatelliteIcon(23, 83, RGB565_GREENYELLOW);
  display->setTextColor(RGB565_GREENYELLOW);
  display->setTextSize(2);
  display->setCursor(11, 100);
  display->printf("%lu", static_cast<unsigned long>(used));
  display->setTextSize(1);
  display->setCursor(11, 119);
  display->setTextColor(RGB565_DARKGRAY);
  display->print("SAT");

  display->setTextColor(RGB565_WHITE);
  display->setTextSize(6);
  char speedText[16];
  const double speedKmph = gps.speed.isValid() && gps.speed.age() < kFixFreshMs
                               ? gps.speed.kmph()
                               : 0.0;
  const double speed = appConfig.imperialUnits ? speedKmph * 0.621371 : speedKmph;
  snprintf(speedText, sizeof(speedText), "%.*f",
           static_cast<int>(appConfig.speedDecimals), speed);
  const int speedWidth = strlen(speedText) * 36;
  display->setCursor(kSpeedRightX - speedWidth, 68);
  display->print(speedText);
  display->setTextSize(2);
  display->setTextColor(RGB565_CYAN);
  display->setCursor(253, 100);
  display->print(appConfig.imperialUnits ? "mph" : "km/h");

  if (preview) {
    display->setTextSize(1);
    display->setTextColor(RGB565_CYAN);
    display->setCursor(253, 128);
    display->print("PREVIEW");
  } else if (hasRecentFix()) {
    const double lat = gps.location.lat();
    const double lon = gps.location.lng();
    display->setTextSize(1);
    display->setTextColor(RGB565_DARKGRAY);
    if (gps.time.isValid()) {
      char displayTime[6];
      formatDisplayClock(displayTime, sizeof(displayTime), gps.time.hour(),
                         gps.time.minute());
      display->setCursor(72, setupPortal.isActive() ? 129 : 157);
      display->printf("%s %s  %.5f%c %.5f%c",
                      appConfig.timezoneConfigured ? "LOC" : "UTC", displayTime,
                      fabs(lat), lat >= 0 ? 'N' : 'S',
                      fabs(lon), lon >= 0 ? 'E' : 'W');
    } else {
      display->setCursor(96, setupPortal.isActive() ? 129 : 157);
      display->printf("%.5f%c %.5f%c",
                      fabs(lat), lat >= 0 ? 'N' : 'S',
                      fabs(lon), lon >= 0 ? 'E' : 'W');
    }
  }
  drawWifiConnectionInfo();
}

void drawSkyPlot() {
  constexpr int centerX = 92;
  constexpr int centerY = 100;
  constexpr int radius = 65;
  const uint16_t grid = RGB565_DARKSLATEGRAY;

  display->drawCircle(centerX, centerY, radius, grid);
  display->drawCircle(centerX, centerY, radius * 2 / 3, grid);
  display->drawCircle(centerX, centerY, radius / 3, grid);
  display->drawFastHLine(centerX - radius, centerY, radius * 2, grid);
  display->drawFastVLine(centerX, centerY - radius, radius * 2, grid);
  display->setTextSize(1);
  display->setTextColor(RGB565_DARKGRAY);
  display->setCursor(centerX - 3, centerY - radius - 9);
  display->print("N");
  display->setCursor(centerX + radius + 2, centerY - 3);
  display->print("E");
  display->setCursor(centerX - 3, centerY + radius + 1);
  display->print("S");
  display->setCursor(centerX - radius - 9, centerY - 3);
  display->print("W");

  if (!lastGsvMs || millis() - lastGsvMs >= kFixFreshMs) return;

  for (uint8_t i = 0; i < satelliteCount; ++i) {
    const Satellite &satellite = satellites[i];
    const double azimuthRadians = satellite.azimuth * DEG_TO_RAD;
    const double distance = radius * (90 - satellite.elevation) / 90.0;
    const int x = centerX + static_cast<int>(lround(distance * sin(azimuthRadians)));
    const int y = centerY - static_cast<int>(lround(distance * cos(azimuthRadians)));
    const bool used = isSatelliteUsed(satellite.id);
    const uint16_t color = used ? RGB565_GREENYELLOW
                                : (satellite.signalDbHz >= 20 ? RGB565_ORANGE : RGB565_DARKGRAY);
    display->fillCircle(x, y, 5, color);
    display->setTextSize(1);
    display->setTextColor(RGB565_WHITE);
    display->setCursor(x + 6, y - 4);
    display->printf("%u", satellite.id);
  }
}

void drawAcquisitionScreen(uint32_t gpsBytesPerSecond) {
  display->fillScreen(RGB565_BLACK);
  display->setTextSize(1);
  display->setTextColor(RGB565_CYAN);
  display->setCursor(8, 5);
  display->print("SEARCHING");
  display->setTextColor(RGB565_WHITE);
  display->setCursor(87, 5);
  if (lastGsvMs && millis() - lastGsvMs < kFixFreshMs) {
    display->printf("IN VIEW %u", satellitesInView);
  } else {
    display->print("IN VIEW --");
  }
  display->setCursor(226, 5);
  display->printf("USED %lu", static_cast<unsigned long>(satellitesUsed()));
  display->drawFastHLine(8, 17, 304, RGB565_DARKSLATEGRAY);

  drawSkyPlot();

  display->setTextColor(compassDebug.headingValid() ? RGB565_CYAN : RGB565_DARKGRAY);
  display->setTextSize(2);
  display->setCursor(202, 66);
  if (compassDebug.headingValid()) {
    display->printf("HDG %03d", static_cast<int>(lround(compassHeadingWithDeclination())) % 360);
  } else {
    display->print("HDG ---");
  }
  display->setTextSize(1);
  display->setCursor(202, 84);
  display->print(compassDebug.calibrationValid() ? "calibrated" : "send c to calibrate");

  display->setTextColor(RGB565_GREENYELLOW);
  display->fillCircle(190, 43, 4, RGB565_GREENYELLOW);
  display->setCursor(199, 39);
  display->print("USED");
  display->setTextColor(RGB565_ORANGE);
  display->fillCircle(252, 43, 4, RGB565_ORANGE);
  display->setCursor(261, 39);
  display->print("SEEN");

  if (gps.time.isValid()) {
    char displayTime[6];
    formatDisplayClock(displayTime, sizeof(displayTime), gps.time.hour(),
                       gps.time.minute());
    display->setTextColor(RGB565_DARKGRAY);
    display->setCursor(205, setupPortal.isActive() ? 128 : 148);
    display->printf("%s %s", appConfig.timezoneConfigured ? "LOC" : "UTC",
                    displayTime);
  }
  if (!setupPortal.isActive()) {
    display->setTextColor(RGB565_DARKGRAY);
    display->setCursor(205, 160);
    display->printf("%lu B/s", static_cast<unsigned long>(gpsBytesPerSecond));
  }
  drawWifiConnectionInfo();
}

void drawScreen(uint32_t gpsBytesPerSecond) {
  if (previewMode || hasRecentFix()) {
    drawDrivingScreen(previewMode);
  } else {
    drawAcquisitionScreen(gpsBytesPerSecond);
  }
  display->flush();
}
}  // namespace

void setup() {
  Serial.begin(115200);
  Serial1.begin(GPS_BAUD, SERIAL_8N1, kGpsRxPin, kGpsTxPin);
  delay(250);

  loadAppConfig(appConfig);

  pinMode(kPreviewButtonPin, INPUT_PULLUP);
  previewButtonLastReading = digitalRead(kPreviewButtonPin);
  previewButtonStableState = previewButtonLastReading;
  previewButtonChangedAtMs = millis();

  pinMode(kDisplayPowerPin, OUTPUT);
  digitalWrite(kDisplayPowerPin, HIGH);
  compassDebug.begin(Wire, kI2cSdaPin, kI2cSclPin);
  setupPortal.setCompassStatus(
      compassDebug.isDetected(), compassDebug.isCalibrating(),
      compassDebug.calibrationValid(), compassDebug.calibrationSamples(),
      compassDebug.isDetected()
          ? (compassDebug.calibrationValid() ? "Compass ready." : "Compass detected; calibration needed.")
          : "Compass not detected.");
  pinMode(kBacklightPin, OUTPUT);
  applyBrightness();

  if (!display->begin()) {
#if DEBUG_NMEA || DEBUG_COMPASS
    Serial.println("LCD initialization failed");
#endif
    return;
  }

  display->fillScreen(RGB565_BLACK);
  display->flush();
  if (setupPortal.begin(appConfig)) {
    setupWifiStartedMs = millis();
#if DEBUG_NMEA || DEBUG_COMPASS
    Serial.println("Setup Wi-Fi ready at http://192.168.4.1.");
#endif
  } else {
#if DEBUG_NMEA || DEBUG_COMPASS
    Serial.println("Setup Wi-Fi failed to start; GPS display will continue.");
#endif
  }
#if DEBUG_NMEA
  Serial.println("GPS display ready; raw GPS data follows on USB serial at 115200 baud.");
  Serial.printf("GPS UART: RX GPIO%d, TX GPIO%d, %d baud\r\n",
                kGpsRxPin, kGpsTxPin, GPS_BAUD);
#endif
#if DEBUG_COMPASS
  Serial.printf("I2C compass: SDA GPIO%d, SCL GPIO%d\r\n",
                kI2cSdaPin, kI2cSclPin);
  Serial.println("Compass calibration: send 'c', rotate level through 360 degrees, then send 's'.");
#endif
}

void loop() {
  static uint32_t lastReport = millis();
  static uint32_t gpsBytes = 0;

  updatePreviewButton();

  while (Serial1.available() > 0) {
    const char incoming = static_cast<char>(Serial1.read());
    gps.encode(incoming);
    collectNmeaCharacter(incoming);
#if DEBUG_NMEA
    // Keep USB serial monitoring best-effort so an unread USB output queue
    // cannot block the main loop and starve the setup web server.
    if (Serial.availableForWrite() > 0) {
      Serial.write(static_cast<uint8_t>(incoming));
    }
#endif
    ++gpsBytes;
  }

  while (Serial.available() > 0) {
    const char input = static_cast<char>(Serial.read());
#if DEBUG_COMPASS
    compassDebug.handleSerialCommand(input);
#else
    (void)input;
#endif
  }

  setupPortal.handleClient();
  const SetupPortal::CompassAction compassAction = setupPortal.takeCompassAction();
  switch (compassAction) {
    case SetupPortal::CompassAction::Start:
      if (compassDebug.startCalibration()) {
        setupPortal.setCompassStatus(true, true, compassDebug.calibrationValid(), 0,
                                     "Rotate slowly through one full turn while level.");
      } else {
        setupPortal.setCompassStatus(false, false, compassDebug.calibrationValid(), 0,
                                     "Compass not detected.");
      }
      break;
    case SetupPortal::CompassAction::Save: {
      const CompassDebug::CalibrationResult result = compassDebug.finishCalibration();
      const char *message = "Calibration saved.";
      if (result == CompassDebug::CalibrationResult::NotRunning) {
        message = "No calibration is running.";
      } else if (result == CompassDebug::CalibrationResult::InsufficientRotation) {
        message = "Not enough rotation or samples. Start again and rotate a full turn slowly.";
      } else if (result == CompassDebug::CalibrationResult::StorageError) {
        message = "Could not save calibration to device storage.";
      }
      setupPortal.setCompassStatus(compassDebug.isDetected(), false,
                                   compassDebug.calibrationValid(),
                                   compassDebug.calibrationSamples(), message);
      break;
    }
    case SetupPortal::CompassAction::Cancel:
      compassDebug.cancelCalibration();
      setupPortal.setCompassStatus(compassDebug.isDetected(), false,
                                   compassDebug.calibrationValid(),
                                   compassDebug.calibrationSamples(),
                                   "Calibration cancelled.");
      break;
    case SetupPortal::CompassAction::None:
      break;
  }
  compassDebug.update(millis());
  setupPortal.setCompassStatus(compassDebug.isDetected(),
                               compassDebug.isCalibrating(),
                               compassDebug.calibrationValid(),
                               compassDebug.calibrationSamples());
  if (setupPortal.takeConfigChanged()) applyBrightness();
  if (setupPortal.isActive() && !setupPortal.hasClient() &&
      millis() - setupWifiStartedMs >= kSetupWifiWindowMs) {
    setupPortal.end();
#if DEBUG_NMEA || DEBUG_COMPASS
    Serial.println("Setup Wi-Fi closed after the 5-minute setup window.");
#endif
  }

  if (millis() - lastReport >= 1000) {
    lastReport += 1000;
    drawScreen(gpsBytes);
    gpsBytes = 0;
  }
}
