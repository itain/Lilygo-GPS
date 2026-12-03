#pragma once

#include "AppConfig.h"

#include <WebServer.h>

class SetupPortal {
 public:
  SetupPortal();

  bool begin(AppConfig &config);
  void end();
  void handleClient();
  bool isActive() const;
  bool hasClient() const;
  bool takeConfigChanged();

 private:
  void sendConfig();
  void saveConfig();
  bool active_ = false;
  bool configChanged_ = false;
  AppConfig *config_ = nullptr;
  WebServer server_;
};

extern const char *const kSetupWifiSsid;
extern const char *const kSetupWifiPassword;
