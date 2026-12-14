#include "SetupPortal.h"

#include <WiFi.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef SETUP_WIFI_SSID
#define SETUP_WIFI_SSID "GPS-Display-Setup"
#endif

#ifndef SETUP_WIFI_PASSWORD
#define SETUP_WIFI_PASSWORD "GPSsetup26"
#endif

const char *const kSetupWifiSsid = SETUP_WIFI_SSID;
const char *const kSetupWifiPassword = SETUP_WIFI_PASSWORD;

namespace {
const char kSetupPage[] PROGMEM = R"HTML(
<!doctype html>
<html lang="en">
<head>
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <meta charset="utf-8">
  <title>GPS display setup</title>
  <style>
    body { font: 16px system-ui, sans-serif; margin: 0 auto; max-width: 32rem;
           padding: 1rem; background: #101820; color: #edf2f4; }
    h1 { font-size: 1.5rem; }
    label { display: block; margin: 1.2rem 0 .35rem; font-weight: 600; }
    input, select, button { box-sizing: border-box; font: inherit; padding: .65rem;
                            border-radius: .4rem; }
    input[type=number], select { width: 100%; }
    .signed-input { display: flex; gap: .5rem; }
    .signed-input select { flex: 0 0 6rem; }
    .signed-input input { flex: 1; min-width: 0; }
    input[type=range] { width: 100%; }
    button { border: 0; background: #00a6c8; color: #001219; font-weight: 700;
             margin-top: .6rem; }
    button:disabled { opacity: .45; }
    .hint { color: #b7c4cc; font-size: .9rem; }
    #status { min-height: 1.5rem; color: #b9fbc0; }
  </style>
</head>
<body>
  <h1>GPS display setup</h1>
  <p class="hint">Phone time zone: <span id="phoneZone">detecting</span></p>

  <form id="settings">
    <label for="offset">UTC offset (minutes)</label>
    <div class="signed-input">
      <select id="offsetSign" name="offsetSign" aria-label="UTC offset sign">
        <option value="1">UTC +</option>
        <option value="-1">UTC −</option>
      </select>
      <input id="offset" name="offset" type="number" min="0" max="840" step="1" required>
    </div>
    <button type="button" id="usePhone">Use phone's current offset</button>
    <p class="hint">The phone button is optional: you can set a different fixed UTC offset here. Positive values are east of UTC. Update the offset manually after a seasonal clock change.</p>

    <label for="declination">Magnetic declination (degrees; east positive)</label>
    <div class="signed-input">
      <select id="declinationSign" name="declinationSign" aria-label="Declination sign">
        <option value="1">East +</option>
        <option value="-1">West −</option>
      </select>
      <input id="declination" name="declination" type="number" min="0" max="180" step="0.1" required>
    </div>
    <p class="hint">Added to the compass heading to reference true north, matching GPS course. Find your local value from a map or geomagnetic calculator.</p>

    <label for="units">Speed units</label>
    <select id="units" name="units">
      <option value="metric">Metric (km/h)</option>
      <option value="imperial">Imperial (mph)</option>
    </select>

    <label for="speedDecimals">Speed decimal places</label>
    <select id="speedDecimals" name="speedDecimals">
      <option value="0">0</option>
      <option value="1">1</option>
      <option value="2">2</option>
    </select>

    <label for="brightness">Screen brightness: <span id="brightnessValue"></span>%</label>
    <input id="brightness" name="brightness" type="range" min="5" max="100" step="1">

    <button type="submit">Save settings</button>
  </form>
  <h2>Compass calibration</h2>
  <p class="hint">Keep the boxed unit level. Start calibration, slowly rotate it through one full turn over at least 20 seconds, then save. Avoid tilting while turning.</p>
  <button type="button" id="startCalibration">Start calibration</button>
  <button type="button" id="saveCalibration">Save calibration</button>
  <button type="button" id="cancelCalibration">Cancel</button>
  <p id="calibrationStatus" role="status">Loading compass status…</p>
  <p id="status" role="status"></p>

  <script>
    const form = document.getElementById('settings');
    const offset = document.getElementById('offset');
    const offsetSign = document.getElementById('offsetSign');
    const declination = document.getElementById('declination');
    const declinationSign = document.getElementById('declinationSign');
    const phoneZone = document.getElementById('phoneZone');
    const brightness = document.getElementById('brightness');
    const brightnessValue = document.getElementById('brightnessValue');
    const status = document.getElementById('status');
    const calibrationStatus = document.getElementById('calibrationStatus');
    const startCalibration = document.getElementById('startCalibration');
    const saveCalibration = document.getElementById('saveCalibration');
    const cancelCalibration = document.getElementById('cancelCalibration');
    let calibrationPollTimer = null;
    let calibrationStatusRequestActive = false;
    const zoneName = Intl.DateTimeFormat().resolvedOptions().timeZone || 'unknown';
    phoneZone.textContent = zoneName;

    function phoneOffsetMinutes() { return -new Date().getTimezoneOffset(); }
    function updateBrightnessLabel() { brightnessValue.textContent = brightness.value; }
    function updateOffsetLimit() {
      offset.max = offsetSign.value === '-1' ? '720' : '840';
      if (Number(offset.value) > Number(offset.max)) offset.value = offset.max;
    }
    function setOffset(totalMinutes) {
      offsetSign.value = totalMinutes < 0 ? '-1' : '1';
      updateOffsetLimit();
      offset.value = Math.abs(totalMinutes);
    }
    offsetSign.addEventListener('change', updateOffsetLimit);
    document.getElementById('usePhone').addEventListener('click', () => {
      setOffset(phoneOffsetMinutes());
      status.textContent = 'Phone offset filled in. Save settings to apply it.';
    });
    brightness.addEventListener('input', updateBrightnessLabel);

    async function refreshCalibrationStatus() {
      if (calibrationStatusRequestActive) return;
      calibrationStatusRequestActive = true;
      try {
        const response = await fetch('/api/calibration', { cache: 'no-store' });
        const c = await response.json();
        startCalibration.disabled = !c.available || c.running;
        saveCalibration.disabled = !c.running;
        cancelCalibration.disabled = !c.running;
        calibrationStatus.textContent = c.running
          ? `Calibrating: ${c.samples} samples. Keep rotating level, then save.`
          : c.message;
        if (c.running && calibrationPollTimer === null) {
          calibrationPollTimer = setInterval(refreshCalibrationStatus, 1000);
        } else if (!c.running && calibrationPollTimer !== null) {
          clearInterval(calibrationPollTimer);
          calibrationPollTimer = null;
        }
      } catch (_) {
        calibrationStatus.textContent = 'Could not read compass status.';
      } finally {
        calibrationStatusRequestActive = false;
      }
    }

    async function requestCalibration(action) {
      startCalibration.disabled = saveCalibration.disabled = cancelCalibration.disabled = true;
      calibrationStatus.textContent = 'Sending request…';
      try {
        const response = await fetch('/api/calibration', {
          method: 'POST',
          headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
          body: new URLSearchParams({ action })
        });
        if (!response.ok) calibrationStatus.textContent = await response.text();
        await new Promise(resolve => setTimeout(resolve, 250));
        await refreshCalibrationStatus();
      } catch (_) {
        calibrationStatus.textContent = 'Could not reach the display.';
      }
    }
    startCalibration.addEventListener('click', () => requestCalibration('start'));
    saveCalibration.addEventListener('click', () => requestCalibration('save'));
    cancelCalibration.addEventListener('click', () => requestCalibration('cancel'));
    refreshCalibrationStatus();

    fetch('/api/config').then(r => r.json()).then(c => {
      setOffset(c.utcOffsetMinutes);
      declinationSign.value = c.magneticDeclinationDegrees < 0 ? '-1' : '1';
      declination.value = Math.abs(c.magneticDeclinationDegrees);
      document.getElementById('units').value = c.imperialUnits ? 'imperial' : 'metric';
      document.getElementById('speedDecimals').value = c.speedDecimals;
      brightness.value = c.brightnessPercent;
      if (!c.timezoneConfigured) setOffset(phoneOffsetMinutes());
      updateBrightnessLabel();
    }).catch(() => { status.textContent = 'Could not load saved settings.'; });

    form.addEventListener('submit', async event => {
      event.preventDefault();
      status.textContent = 'Saving…';
      const data = new URLSearchParams(new FormData(form));
      const controller = new AbortController();
      const timeout = setTimeout(() => controller.abort(), 15000);
      try {
        const response = await fetch('/api/config', {
          method: 'POST',
          headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
          body: data,
          signal: controller.signal
        });
        status.textContent = response.ok ? 'Saved.' : await response.text();
      } catch (_) {
        status.textContent = 'No response from the display. Reconnect and reload settings to check whether they were saved.';
      } finally {
        clearTimeout(timeout);
      }
    });
  </script>
</body>
</html>
)HTML";

bool parseInteger(const String &text, long &value) {
  if (text.length() == 0) return false;
  const char *start = text.c_str();
  char *end = nullptr;
  value = strtol(start, &end, 10);
  return end != start && *end == '\0';
}

bool parseDecimal(const String &text, double &value) {
  if (text.length() == 0) return false;
  const char *start = text.c_str();
  char *end = nullptr;
  value = strtod(start, &end);
  return end != start && *end == '\0' && isfinite(value);
}
}  // namespace

SetupPortal::SetupPortal() : server_(80) {
  server_.on("/", HTTP_GET, [this]() {
    server_.sendHeader("Cache-Control", "no-store");
    server_.send_P(200, "text/html; charset=utf-8", kSetupPage);
  });
  server_.on("/api/config", HTTP_GET, [this]() { sendConfig(); });
  server_.on("/api/config", HTTP_POST, [this]() { saveConfig(); });
  server_.on("/api/calibration", HTTP_GET, [this]() { sendCompassStatus(); });
  server_.on("/api/calibration", HTTP_POST, [this]() { requestCompassAction(); });
  server_.onNotFound([this]() { server_.send(404, "text/plain", "Not found"); });
}

bool SetupPortal::begin(AppConfig &config) {
  if (active_) return true;
  if (!kSetupWifiSsid || strlen(kSetupWifiSsid) == 0 ||
      strlen(kSetupWifiSsid) > 32) {
    return false;
  }

  const char *password = kSetupWifiPassword;
  if (password && password[0] == '\0') password = nullptr;
  if (password && (strlen(password) < 8 || strlen(password) > 63)) return false;

  config_ = &config;
  WiFi.mode(WIFI_AP);
  if (!WiFi.softAP(kSetupWifiSsid, password, 1, false, 1)) {
    WiFi.mode(WIFI_OFF);
    config_ = nullptr;
    return false;
  }
  server_.begin();
  active_ = true;
  return true;
}

void SetupPortal::end() {
  if (!active_) return;
  server_.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_OFF);
  active_ = false;
  config_ = nullptr;
}

void SetupPortal::handleClient() {
  if (active_) server_.handleClient();
}

bool SetupPortal::isActive() const {
  return active_;
}

bool SetupPortal::hasClient() const {
  return active_ && WiFi.softAPgetStationNum() > 0;
}

bool SetupPortal::takeConfigChanged() {
  const bool changed = configChanged_;
  configChanged_ = false;
  return changed;
}

SetupPortal::CompassAction SetupPortal::takeCompassAction() {
  const CompassAction action = compassAction_;
  compassAction_ = CompassAction::None;
  return action;
}

void SetupPortal::setCompassStatus(bool available, bool running, bool calibrated,
                                  uint32_t samples, const char *message) {
  compassAvailable_ = available;
  compassRunning_ = running;
  compassCalibrated_ = calibrated;
  compassSamples_ = samples;
  if (message) compassMessage_ = message;
}

void SetupPortal::sendConfig() {
  if (!config_) {
    server_.send(503, "text/plain", "Configuration unavailable");
    return;
  }

  String json;
  json.reserve(128);
  json += "{\"utcOffsetMinutes\":";
  json += String(config_->utcOffsetMinutes);
  json += ",\"magneticDeclinationDegrees\":";
  json += String(config_->magneticDeclinationTenths / 10.0f, 1);
  json += ",\"timezoneConfigured\":";
  json += config_->timezoneConfigured ? "true" : "false";
  json += ",\"imperialUnits\":";
  json += config_->imperialUnits ? "true" : "false";
  json += ",\"speedDecimals\":";
  json += String(config_->speedDecimals);
  json += ",\"brightnessPercent\":";
  json += String(config_->brightnessPercent);
  json += "}";
  server_.sendHeader("Cache-Control", "no-store");
  server_.send(200, "application/json", json);
}

void SetupPortal::sendCompassStatus() {
  String json;
  json.reserve(128);
  json += "{\"available\":";
  json += compassAvailable_ ? "true" : "false";
  json += ",\"running\":";
  json += compassRunning_ ? "true" : "false";
  json += ",\"calibrated\":";
  json += compassCalibrated_ ? "true" : "false";
  json += ",\"samples\":";
  json += String(compassSamples_);
  json += ",\"message\":\"";
  json += compassMessage_;
  json += "\"}";
  server_.sendHeader("Cache-Control", "no-store");
  server_.send(200, "application/json", json);
}

void SetupPortal::requestCompassAction() {
  if (!compassAvailable_) {
    server_.send(409, "text/plain", "Compass not detected");
    return;
  }
  if (compassAction_ != CompassAction::None) {
    server_.send(409, "text/plain", "A compass request is already pending");
    return;
  }

  if (!server_.hasArg("action")) {
    server_.send(400, "text/plain", "Missing compass action");
    return;
  }
  const String action = server_.arg("action");
  if (action == "start") compassAction_ = CompassAction::Start;
  else if (action == "save") compassAction_ = CompassAction::Save;
  else if (action == "cancel") compassAction_ = CompassAction::Cancel;
  else {
    server_.send(400, "text/plain", "Unknown compass action");
    return;
  }
  server_.send(202, "text/plain", "Compass action accepted");
}

void SetupPortal::saveConfig() {
  if (!config_) {
    server_.send(503, "text/plain", "Configuration unavailable");
    return;
  }

  long offsetMagnitude = 0;
  long brightnessPercent = 0;
  long speedDecimals = 0;
  double declinationDegrees = 0.0;
  if (!server_.hasArg("offset") || !server_.hasArg("offsetSign") ||
      !server_.hasArg("declinationSign") || !server_.hasArg("units") ||
      !server_.hasArg("brightness") || !server_.hasArg("declination") ||
      !server_.hasArg("speedDecimals") ||
      !parseInteger(server_.arg("offset"), offsetMagnitude) ||
      !parseInteger(server_.arg("brightness"), brightnessPercent) ||
      !parseInteger(server_.arg("speedDecimals"), speedDecimals) ||
      !parseDecimal(server_.arg("declination"), declinationDegrees) ||
      offsetMagnitude < 0 || offsetMagnitude > 840 ||
      declinationDegrees < 0.0 || declinationDegrees > 180.0 ||
      speedDecimals < 0 || speedDecimals > 2 ||
      brightnessPercent < 5 || brightnessPercent > 100) {
    server_.send(400, "text/plain", "Invalid offset, declination, or brightness value");
    return;
  }

  const String units = server_.arg("units");
  const String offsetSignText = server_.arg("offsetSign");
  const String declinationSignText = server_.arg("declinationSign");
  if (units != "metric" && units != "imperial") {
    server_.send(400, "text/plain", "Invalid speed unit");
    return;
  }
  if ((offsetSignText != "1" && offsetSignText != "-1") ||
      (declinationSignText != "1" && declinationSignText != "-1")) {
    server_.send(400, "text/plain", "Invalid sign value");
    return;
  }

  const long offsetMinutes = offsetMagnitude * offsetSignText.toInt();
  if (offsetMinutes < -720 || offsetMinutes > 840) {
    server_.send(400, "text/plain", "UTC offset must be between -720 and +840 minutes");
    return;
  }
  declinationDegrees *= declinationSignText.toInt();

  AppConfig updated = *config_;
  updated.utcOffsetMinutes = static_cast<int16_t>(offsetMinutes);
  updated.magneticDeclinationTenths = static_cast<int16_t>(lround(declinationDegrees * 10.0));
  updated.timezoneConfigured = true;
  updated.imperialUnits = units == "imperial";
  updated.speedDecimals = static_cast<uint8_t>(speedDecimals);
  updated.brightnessPercent = static_cast<uint8_t>(brightnessPercent);

  if (!saveAppConfig(updated)) {
    server_.send(500, "text/plain", "Could not save settings to flash");
    return;
  }

  *config_ = updated;
  configChanged_ = true;
  server_.send(200, "text/plain", "Saved.");
}
