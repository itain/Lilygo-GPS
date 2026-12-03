#include "SetupPortal.h"

#include <WiFi.h>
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
    input[type=range] { width: 100%; }
    button { border: 0; background: #00a6c8; color: #001219; font-weight: 700;
             margin-top: .6rem; }
    .hint { color: #b7c4cc; font-size: .9rem; }
    #status { min-height: 1.5rem; color: #b9fbc0; }
  </style>
</head>
<body>
  <h1>GPS display setup</h1>
  <p class="hint">Phone time zone: <span id="phoneZone">detecting</span></p>

  <form id="settings">
    <label for="offset">UTC offset (minutes)</label>
    <input id="offset" name="offset" type="number" min="-720" max="840" step="1" required>
    <button type="button" id="usePhone">Use phone's current offset</button>
    <p class="hint">Positive values are east of UTC. This saves today's offset; use the button again after a seasonal clock change.</p>

    <label for="units">Speed units</label>
    <select id="units" name="units">
      <option value="metric">Metric (km/h)</option>
      <option value="imperial">Imperial (mph)</option>
    </select>

    <label for="brightness">Screen brightness: <span id="brightnessValue"></span>%</label>
    <input id="brightness" name="brightness" type="range" min="5" max="100" step="1">

    <button type="submit">Save settings</button>
  </form>
  <p id="status" role="status"></p>

  <script>
    const form = document.getElementById('settings');
    const offset = document.getElementById('offset');
    const phoneZone = document.getElementById('phoneZone');
    const brightness = document.getElementById('brightness');
    const brightnessValue = document.getElementById('brightnessValue');
    const status = document.getElementById('status');
    const zoneName = Intl.DateTimeFormat().resolvedOptions().timeZone || 'unknown';
    phoneZone.textContent = zoneName;

    function phoneOffsetMinutes() { return -new Date().getTimezoneOffset(); }
    function updateBrightnessLabel() { brightnessValue.textContent = brightness.value; }
    document.getElementById('usePhone').addEventListener('click', () => {
      offset.value = phoneOffsetMinutes();
      status.textContent = 'Phone offset filled in. Save settings to apply it.';
    });
    brightness.addEventListener('input', updateBrightnessLabel);

    fetch('/api/config').then(r => r.json()).then(c => {
      offset.value = c.utcOffsetMinutes;
      document.getElementById('units').value = c.imperialUnits ? 'imperial' : 'metric';
      brightness.value = c.brightnessPercent;
      if (!c.timezoneConfigured) offset.value = phoneOffsetMinutes();
      updateBrightnessLabel();
    }).catch(() => { status.textContent = 'Could not load saved settings.'; });

    form.addEventListener('submit', async event => {
      event.preventDefault();
      status.textContent = 'Saving…';
      const data = new URLSearchParams(new FormData(form));
      try {
        const response = await fetch('/api/config', {
          method: 'POST',
          headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
          body: data
        });
        status.textContent = response.ok ? 'Saved.' : await response.text();
      } catch (_) {
        status.textContent = 'Could not reach the display.';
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
}  // namespace

SetupPortal::SetupPortal() : server_(80) {
  server_.on("/", HTTP_GET, [this]() {
    server_.sendHeader("Cache-Control", "no-store");
    server_.send_P(200, "text/html; charset=utf-8", kSetupPage);
  });
  server_.on("/api/config", HTTP_GET, [this]() { sendConfig(); });
  server_.on("/api/config", HTTP_POST, [this]() { saveConfig(); });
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

void SetupPortal::sendConfig() {
  if (!config_) {
    server_.send(503, "text/plain", "Configuration unavailable");
    return;
  }

  String json;
  json.reserve(128);
  json += "{\"utcOffsetMinutes\":";
  json += String(config_->utcOffsetMinutes);
  json += ",\"timezoneConfigured\":";
  json += config_->timezoneConfigured ? "true" : "false";
  json += ",\"imperialUnits\":";
  json += config_->imperialUnits ? "true" : "false";
  json += ",\"brightnessPercent\":";
  json += String(config_->brightnessPercent);
  json += "}";
  server_.sendHeader("Cache-Control", "no-store");
  server_.send(200, "application/json", json);
}

void SetupPortal::saveConfig() {
  if (!config_) {
    server_.send(503, "text/plain", "Configuration unavailable");
    return;
  }

  long offsetMinutes = 0;
  long brightnessPercent = 0;
  if (!server_.hasArg("offset") || !server_.hasArg("units") ||
      !server_.hasArg("brightness") ||
      !parseInteger(server_.arg("offset"), offsetMinutes) ||
      !parseInteger(server_.arg("brightness"), brightnessPercent) ||
      offsetMinutes < -720 || offsetMinutes > 840 ||
      brightnessPercent < 5 || brightnessPercent > 100) {
    server_.send(400, "text/plain", "Invalid offset or brightness value");
    return;
  }

  const String units = server_.arg("units");
  if (units != "metric" && units != "imperial") {
    server_.send(400, "text/plain", "Invalid speed unit");
    return;
  }

  AppConfig updated = *config_;
  updated.utcOffsetMinutes = static_cast<int16_t>(offsetMinutes);
  updated.timezoneConfigured = true;
  updated.imperialUnits = units == "imperial";
  updated.brightnessPercent = static_cast<uint8_t>(brightnessPercent);

  if (!saveAppConfig(updated)) {
    server_.send(500, "text/plain", "Could not save settings to flash");
    return;
  }

  *config_ = updated;
  configChanged_ = true;
  server_.send(200, "text/plain", "Saved.");
}
