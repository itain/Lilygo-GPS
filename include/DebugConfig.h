#pragma once

// Defaults for builds that do not provide PlatformIO build flags.
#ifndef DEBUG_NMEA
#define DEBUG_NMEA 0
#endif

#ifndef DEBUG_COMPASS
#define DEBUG_COMPASS 0
#endif

// Fixed angle between the magnetometer's assumed forward axis and the unit's
// forward direction, in degrees.
#ifndef COMPASS_HEADING_OFFSET_DEG
#define COMPASS_HEADING_OFFSET_DEG 0
#endif
