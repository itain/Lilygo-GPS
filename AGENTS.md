# Project instructions

## Project

Firmware for a LilyGO T-Display-S3 GPS display. The initial target is to show
position and GPS time from an NMEA receiver, with direction of travel while
moving. A Beitian BN-880 GNSS module has been selected; its compass chipset is
not yet confirmed. A GY-86 may later provide barometer data.

## Development environment

- Build from the project root with `pio run`.
- Build and upload with `./scripts/build_upload.sh [serial-port]`.
- Open serial output with `pio device monitor --baud 115200`.
- PlatformIO environment: `lilygo-t-display-s3` (ESP32-S3, Arduino framework).
- GPS parsing should support standard NMEA receivers (including u-blox NEO and
  MediaTek-based modules); do not assume a vendor-specific binary protocol.
- `TinyGPSPlus` is included as the initial NMEA parser dependency.
- `Arduino_GFX` drives the built-in ST7789 display in landscape (320 × 170).
  The project must initialize display power (GPIO 15) and backlight (GPIO 38).
  Rendering uses one full-screen `Arduino_Canvas` framebuffer and flushes each
  completed frame over the CPU-driven 8-bit parallel bus; this path does not use
  DMA.
- The onboard user button (GPIO 14, active low) toggles a driving-screen preview
  with a sample heading, so the display layout can be checked without a GPS fix.
- No button is required for configuration: the Wi-Fi setup AP starts at boot
  and accepts one connected client. It closes after 5 minutes if no client is
  connected; an active client keeps it open until disconnecting.
- GPS UART monitoring uses GPIO44 (ESP32 RX) and GPIO43 (ESP32 TX), at 9600
  baud in the current PlatformIO configuration. TinyGPSPlus parses NMEA; raw
  receiver bytes can be sent to USB serial at 115200 baud when `DEBUG_NMEA=1`.
  `DEBUG_NMEA` and `DEBUG_COMPASS` are compile-time PlatformIO build flags;
  the current development defaults suppress NMEA output and enable compass
  diagnostics. Set either to `0` to suppress its diagnostic output while
  keeping sensor parsing and heading behavior enabled. While acquiring
  a fix, the display shows an NMEA GSV sky plot with satellites in view and
  used. With a recent fix, it shows a heading tape, large configurable km/h or
  mph speed, satellite count, local time when configured (otherwise UTC), and
  small coordinates. Heading uses course over ground while moving and a
  calibrated magnetometer while stationary. The configured magnetic
  declination converts the compass heading to true north.
- The BN-880 compass uses I2C SDA GPIO18 and SCL GPIO17. The diagnostic driver
  detects common HMC5883L and QMC5883L devices, prints raw axes over USB serial,
  and supports level 2-axis calibration from the setup page (and USB serial
  commands when compass debugging is enabled). It stores calibration in a
  separate ESP32 Preferences/NVS namespace. Magnetic heading is only
  level-compensated; do not claim tilt compensation without an IMU.
  `COMPASS_HEADING_OFFSET_DEG` in PlatformIO build flags corrects the sensor's
  fixed mounting angle and is separate from magnetic declination.

## Implementation guidance

- Keep hardware pin assignments and UART configuration in one documented
  place. Confirm the actual module and wiring before assigning pins.
- Treat course over ground as direction of travel only when the receiver reports
  valid movement/speed; it is not a magnetic heading while stationary.
- Keep GPS, display, and sensor logic separated so barometer and magnetometer
  support does not couple to NMEA parsing.
- Do not assume the BN-880 compass chipset; retain support for both likely
  HMC5883L and QMC5883L variants until the installed chip is identified.
- Prefer small, readable C++ modules and avoid blocking delays in the main
  application loop once data acquisition and UI updates are implemented.

## Configuration

- Configuration is served at `http://192.168.4.1` during the first 5 minutes
  after boot. Before a client connects, the display footer shows the SSID and
  password (or open-network status); after connection, it shows the setup URL.
  Override `SETUP_WIFI_SSID` and
  `SETUP_WIFI_PASSWORD` in `platformio.ini` build flags; use `nullptr` or an
  empty string for an open network. Override `SETUP_WIFI_WINDOW_SECONDS` in
  `platformio.ini` to change the setup window. If the AP has closed, power-cycle
  the unit to open another setup window.
- UTC offset is stored as signed minutes and auto-filled from the phone browser's
  current offset; it must be refreshed after a seasonal clock change.
- Magnetic declination is manually configured in degrees (east positive), stored
  in tenths of a degree in ESP32 Preferences/NVS, and applied to compass heading
  only. The configuration endpoint and NVS schema must keep the default of zero
  for firmware upgrades where this key is absent.
- Speed units and brightness are stored in ESP32 Preferences/NVS. Keep the
  configuration schema version stable for compatible firmware updates.
- Keep generated PlatformIO output under `.pio/` out of version control.
- Do not commit machine-specific upload ports or local PlatformIO package paths.
