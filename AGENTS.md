# Project instructions

## Project

Firmware for a LilyGO T-Display-S3 GPS display. The initial target is to show
position and GPS time from an NMEA receiver, with direction of travel while
moving. Future hardware may add a barometer and a magnetometer.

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
- GPS UART monitoring uses GPIO44 (ESP32 RX) and GPIO43 (ESP32 TX), at 38400
  baud by default. TinyGPSPlus parses NMEA; raw receiver bytes are also bridged
  to USB serial at 115200 baud. While acquiring a fix, the display shows an
  NMEA GSV sky plot with satellites in view and used. With a recent fix, it
  shows a heading tape, large km/h speed, satellite count, UTC, and small
  coordinates. Heading uses course over ground and appears only while moving.

## Implementation guidance

- Keep hardware pin assignments and UART configuration in one documented
  place. Confirm the actual module and wiring before assigning pins.
- Treat course over ground as direction of travel only when the receiver reports
  valid movement/speed; it is not a magnetic heading while stationary.
- Keep GPS, display, and future sensor logic separated so barometer and
  magnetometer support can be added without coupling it to NMEA parsing.
- Do not assume a particular barometer or magnetometer chipset until selected.
- Prefer small, readable C++ modules and avoid blocking delays in the main
  application loop once data acquisition and UI updates are implemented.

## Configuration

- Keep generated PlatformIO output under `.pio/` out of version control.
- Do not commit machine-specific upload ports or local PlatformIO package paths.
