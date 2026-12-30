# Micro Ext Factory App

## Overview
Bench and setup app of the micro ext board (ESP32-S3 N16R8). It opens a Wi-Fi access point and shows every input live, switches inputs and 5 V sensor supplies, updates the firmware and shows the NVS content.

- Wi-Fi network `EXT-XXXXXX` (open), page at `http://micro-ext.local` or `http://192.168.4.1`.
- The input table acts at once and is kept after a restart only once it is saved.
- The CAN controller counts and acknowledges the frames of the other nodes. It never sends one.

## Building & Flashing
```bash
idf.py set-target esp32s3
idf.py build
idf.py flash monitor
```

Package for an update over Wi-Fi (`EXT_bennu.bin`), from the repository root:
```bash
python tools/build_deliveries.py --app ext
```

For the architecture and the web paths, see [TOO.MD](TOO.MD).
