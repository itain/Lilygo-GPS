#!/usr/bin/env bash
set -euo pipefail

project_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$project_dir"

if ! command -v pio >/dev/null 2>&1; then
  echo "PlatformIO CLI (pio) was not found on PATH." >&2
  exit 127
fi

upload_port="${1:-}"

if [[ $# -gt 1 ]]; then
  echo "Usage: $0 [serial-port]" >&2
  echo "Example: $0 /dev/serial/by-id/your-device-id" >&2
  exit 2
fi

echo "Building LilyGO T-Display-S3 firmware..."
pio run -e lilygo-t-display-s3

echo "Uploading firmware..."
if [[ -n "$upload_port" ]]; then
  pio run -e lilygo-t-display-s3 --target upload --upload-port "$upload_port"
else
  pio run -e lilygo-t-display-s3 --target upload
fi

echo "Upload complete. Setup Wi-Fi is available for 10 minutes after boot: GPS-Display-Setup / GPSsetup26 at http://192.168.4.1."
echo "The display switches between satellite acquisition and the driving view; USB serial remains at 115200 baud."
