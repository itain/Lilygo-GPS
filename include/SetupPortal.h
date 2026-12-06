#pragma once

#include "AppConfig.h"

#include <WebServer.h>

class SetupPortal {
 public:
  enum class CompassAction : uint8_t { None, Start, Save, Cancel };

  SetupPortal();

  bool begin(AppConfig &config);
  void end();
  void handleClient();
  bool isActive() const;
  bool hasClient() const;
  bool takeConfigChanged();
  CompassAction takeCompassAction();
  void setCompassStatus(bool available, bool running, bool calibrated,
                        uint32_t samples, const char *message = nullptr);

 private:
  void sendConfig();
  void saveConfig();
  void sendCompassStatus();
  void requestCompassAction();
  bool active_ = false;
  bool configChanged_ = false;
  CompassAction compassAction_ = CompassAction::None;
  bool compassAvailable_ = false;
  bool compassRunning_ = false;
  bool compassCalibrated_ = false;
  uint32_t compassSamples_ = 0;
  const char *compassMessage_ = "Waiting for compass status.";
  AppConfig *config_ = nullptr;
  WebServer server_;
};

extern const char *const kSetupWifiSsid;
extern const char *const kSetupWifiPassword;
