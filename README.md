# VX Binocle — Automotive Digital Instrument Cluster Firmware

[![Build and attach to release](https://github.com/martinroger/vx-binocle-espidf/actions/workflows/release.yml/badge.svg?event=release)](https://github.com/martinroger/vx-binocle-espidf/actions/workflows/release.yml)

## 📖 Project Overview

**VX Binocle** is an open-source, multi-node embedded firmware ecosystem designed to replace the analog instrument cluster in classic sports cars (specifically Opel Speedster / Vauxhall VX220) with modern dual digital displays, real-time sensor ingestion, and CAN bus telemetry.

```mermaid
graph LR
    subgraph Vehicle Sensors
        S1[Wheel Speed Sensor]
        S2[Ignition / Tacho]
        S3[Analog Temp / Fuel]
        S4[Switch Expanders]
    end

    subgraph Node Ecosystem
        ITF[Interface Board - ITF]
        LDB[Left Display Board - LDB]
        RDB[Right Display Board - RDB]
        EMU[Vehicle Emulator - Bench]
    end

    S1 --> ITF
    S2 --> ITF
    S3 --> ITF
    S4 --> ITF

    ITF -->|TWAI / CAN Bus 500kbps| LDB
    ITF -->|TWAI / CAN Bus 500kbps| RDB
    EMU -.->|Simulated Signals / Bench Validation| ITF
```

---

## 🗂️ Repository & Sub-Project Structure

| Directory | Target Hardware | Purpose & Core Capabilities |
| :--- | :--- | :--- |
| **[`interface_board`](interface_board)** | ESP32-S3 | Sensor acquisition node (pulse capture, ADS1115 ADC, TCA9555 expander, TWAI broadcaster). |
| **[`left_screen`](left_screen)** | ESP32-S3 | Primary cluster display (LVGL v9, RPM arc or gear position, shift light and RPM alarm, fuel/coolant/voltage, odometer/trip, overtemperature buzzer). |
| **[`right_screen`](right_screen)** | ESP32-S3 | Secondary cluster display (LVGL v9, speed arc and readout in km/h or mph, fuel/coolant/voltage, odometer/trip, brightness settings). |
| **[`factory apps/ITF factory app`](factory%20apps/ITF%20factory%20app)** | ESP32-S3 | ITF Wi-Fi AP, NVS calibration, gear estimator and ECE R39 settings, IO debug, OTA (local and LDB/RDB over CAN), and safe reboot sequencing. |
| **[`factory apps/left display factory app`](factory%20apps/left%20display%20factory%20app)** | ESP32-S3 | LDB Wi-Fi AP, NVS inspection and wipe, and web-based OTA flashing. |
| **[`factory apps/right display factory app`](factory%20apps/right%20display%20factory%20app)** | ESP32-S3 | RDB Wi-Fi AP, NVS inspection and wipe, and web-based OTA flashing. |
| **[`bennu`](bennu)** | ESP32-S3 | Special delivery recovery payload for remote factory app & SPIFFS overwrite via OTA. |
| **[`emulator-console`](emulator-console)** | ESP32-S3 | Vehicle simulator with serial console, ESPHome firmware, and Node-RED drivecycle replayer. |
| **[`common/display_hw`](common/display_hw)** | Shared | Waveshare 2.8C bring-up on plain `esp_lcd` (ST7701, GT911, TCA9554, LEDC backlight) with `esp_lvgl_adapter` glue (used by `left_screen` and `right_screen`). |
| **[`docs`](docs)** | Documentation | System requirements, operational constraints, and sequence diagrams. |

---

## 📦 Global External Dependency Matrix

The table below summarizes external component dependencies managed via `idf_component.yml` and locked in each sub-project's `dependencies.lock` (`emulator-console` has no lock file, so its versions are not pinned):

| Sub-Project | External Dependency | Locally Installed Version | Version Requirement |
| :--- | :--- | :--- | :--- |
| `emulator-console` | `espressif/ESP32_IO_Expander` | `1.1.1` | `*` |
| `emulator-console` | `espressif/esp-lib-utils` | `0.2.3` | `0.2.*` *(transitive)* |
| `interface_board` | `twai_daemon` | `0.1.0` (`588c470`) | `v0.1.0` |
| `interface_board` | `binocan` | `0.3.0` (`328f1a0`) | `v0.3.0` |
| `interface_board` | `vx-gear-estimator` | `0.1.0` (`0d135d9`) | `main` |
| `interface_board` | `esp-idf-lib/ads111x` | `1.1.14` | `^1.2.2` |
| `interface_board` | `esp-idf-lib/tca95x5` | `1.0.7` | `^1.0.8` |
| `interface_board` | `esp-idf-lib/esp_idf_lib_helpers` | `1.4.0` | `*` *(transitive)* |
| `interface_board` | `esp-idf-lib/i2cdev` | `2.1.2` | `*` *(transitive)* |
| `left_screen` | `twai_daemon` | `0.1.0` (`588c470`) | `v0.1.0` |
| `left_screen` | `binocan` | `0.3.0` (`328f1a0`) | `v0.3.0` |
| `left_screen` | `lvgl/lvgl` | `9.5.0` | `~9.5.0` |
| `left_screen` | `espressif/esp_io_expander_tca9554` | `2.0.3` | `~2.0.3` *(via common/display_hw)* |
| `left_screen` | `espressif/esp_lcd_panel_io_additions` | `1.0.1~1` | `~1.0.1` *(via common/display_hw)* |
| `left_screen` | `espressif/esp_lcd_st7701` | `2.0.3` | `~2.0.3` *(via common/display_hw)* |
| `left_screen` | `espressif/esp_lcd_touch_gt911` | `1.2.1` | `~1.2.1` *(via common/display_hw)* |
| `left_screen` | `espressif/esp_lvgl_adapter` | `0.7.3` | `~0.7.3` *(via common/display_hw)* |
| `left_screen` | `espressif/button` | `4.2.2` | `4.*` *(transitive)* |
| `left_screen` | `espressif/cmake_utilities` | `0.5.3` | `*` / `0.*` *(transitive)* |
| `left_screen` | `espressif/esp_io_expander` | `1.2.1` | `^1` / `^1.2.0` *(transitive)* |
| `left_screen` | `espressif/esp_lcd_touch` | `1.2.1` | `1.*` / `^1.2.0` *(transitive)* |
| `left_screen` | `espressif/esp_lv_decoder` | `0.4.3` | `0.*` *(transitive)* |
| `left_screen` | `espressif/esp_lv_fs` | `1.0.1` | `1.*` *(transitive)* |
| `left_screen` | `espressif/esp_mmap_assets` | `2.0.1` | `>=1.2` *(transitive)* |
| `left_screen` | `espressif/esp_new_jpeg` | `1.0.2` | `1.*` *(transitive)* |
| `left_screen` | `espressif/freetype` | `2.14.3~1` | `2.*` *(transitive)* |
| `left_screen` | `espressif/knob` | `1.1.0` | `1.*` *(transitive)* |
| `left_screen` | `espressif/libpng` | `1.6.58~2` | `1.*` *(transitive)* |
| `left_screen` | `espressif/zlib` | `1.3.2~1` | `^1.2.13` *(transitive)* |
| `right_screen` | `twai_daemon` | `0.1.0` (`588c470`) | `v0.1.0` |
| `right_screen` | `binocan` | `0.3.0` (`328f1a0`) | `v0.3.0` |
| `right_screen` | `lvgl/lvgl` | `9.5.0` | `~9.5.0` |
| `right_screen` | `espressif/esp_io_expander_tca9554` | `2.0.3` | `~2.0.3` *(via common/display_hw)* |
| `right_screen` | `espressif/esp_lcd_panel_io_additions` | `1.0.1~1` | `~1.0.1` *(via common/display_hw)* |
| `right_screen` | `espressif/esp_lcd_st7701` | `2.0.3` | `~2.0.3` *(via common/display_hw)* |
| `right_screen` | `espressif/esp_lcd_touch_gt911` | `1.2.1` | `~1.2.1` *(via common/display_hw)* |
| `right_screen` | `espressif/esp_lvgl_adapter` | `0.7.3` | `~0.7.3` *(via common/display_hw)* |
| `right_screen` | `espressif/button` | `4.2.2` | `4.*` *(transitive)* |
| `right_screen` | `espressif/cmake_utilities` | `0.5.3` | `*` / `0.*` *(transitive)* |
| `right_screen` | `espressif/esp_io_expander` | `1.2.1` | `^1` / `^1.2.0` *(transitive)* |
| `right_screen` | `espressif/esp_lcd_touch` | `1.2.1` | `1.*` / `^1.2.0` *(transitive)* |
| `right_screen` | `espressif/esp_lv_decoder` | `0.4.3` | `0.*` *(transitive)* |
| `right_screen` | `espressif/esp_lv_fs` | `1.0.1` | `1.*` *(transitive)* |
| `right_screen` | `espressif/esp_mmap_assets` | `2.0.1` | `>=1.2` *(transitive)* |
| `right_screen` | `espressif/esp_new_jpeg` | `1.0.2` | `1.*` *(transitive)* |
| `right_screen` | `espressif/freetype` | `2.14.3~1` | `2.*` *(transitive)* |
| `right_screen` | `espressif/knob` | `1.1.0` | `1.*` *(transitive)* |
| `right_screen` | `espressif/libpng` | `1.6.58~2` | `1.*` *(transitive)* |
| `right_screen` | `espressif/zlib` | `1.3.2~1` | `^1.2.13` *(transitive)* |
| `factory apps/ITF factory app` | `twai_daemon` | `0.1.0` (`588c470`) | `v0.1.0` |
| `factory apps/ITF factory app` | `binocan` | `0.3.0` (`328f1a0`) | `v0.3.0` |
| `factory apps/ITF factory app` | `vx-gear-estimator` | `0.1.0` (`0d135d9`) | `main` |
| `factory apps/ITF factory app` | `esp-idf-lib/ads111x` | `1.1.14` | `^1.2.2` |
| `factory apps/ITF factory app` | `esp-idf-lib/tca95x5` | `1.0.7` | `^1.0.8` |
| `factory apps/ITF factory app` | `esp-idf-lib/esp_idf_lib_helpers` | `1.4.0` | `*` *(transitive)* |
| `factory apps/ITF factory app` | `esp-idf-lib/i2cdev` | `2.1.2` | `*` *(transitive)* |
| `factory apps/ITF factory app` | `espressif/mdns` | `1.14.0` | `*` |
| `factory apps/left display factory app` | `twai_daemon` | `0.1.0` (`588c470`) | `v0.1.0` |
| `factory apps/left display factory app` | `espressif/mdns` | `1.14.0` | `*` |
| `factory apps/right display factory app` | `twai_daemon` | `0.1.0` (`588c470`) | `v0.1.0` |
| `factory apps/right display factory app` | `espressif/mdns` | `1.14.0` | `*` |

---

### Private dependencies in CI

`vx-gear-estimator` is a private repository. The [release workflow](.github/workflows/release.yml) reads it with a fine-grained personal access token stored as the repository secret `VX_GEAR_ESTIMATOR_TOKEN` (read-only `Contents` access to `martinroger/vx-gear-estimator` only). The token is rewritten into the clone URL inside the ESP-IDF container, and `GIT_TERMINAL_PROMPT=0` makes a missing or expired token fail the build immediately. Build jobs time out after 30 minutes.

## 📐 Architecture & Operational Documentation

For technical specifications, platform constraints, and interaction flows, refer to:
- **[System Requirements & Traceability Matrix](docs/REQUIREMENTS.md)**: Formal functional requirements and verification mapping.
- **[Operational & Architecture Constraints](docs/CONSTRAINTS.md)**: Target SoCs, ESP-IDF v5.5.x constraints, and hardware safety rules.
- **[Protocol & State Machine Scenarios](docs/SCENARIOS.md)**: Mermaid sequence diagrams for boot, stream timeouts, and fault alerts.

---

## 🛠️ Build & Compilation Guidelines

This project targets **ESP-IDF v5.5.5** on the **ESP32-S3** architecture (the display stack needs at least v5.5.5, and CI builds with v5.5.5).

```bash
# Build all 3 main cluster applications (ITF once per HW revision, Left Display, Right Display)
python tools/build_main_apps.py --app all

# Build only the v0.4 interface board (--hw takes prev03, v03, v04, a comma list, or all)
python tools/build_main_apps.py --app itf --hw v04

# Clean previous build & root sdkconfig before building main apps
python tools/build_main_apps.py --app all --clean

# Export full flashing bundles (bootloader, partition-table, app binary)
python tools/build_main_apps.py --app itf --flash-bundle --output-dir dist/itf_release

# Generate Bennu Special Delivery Packages (ITF_<hw>_bennu.bin per HW revision, LDB_bennu.bin, RDB_bennu.bin)
python tools/build_deliveries.py --app all

# Check and interactively update project dependencies across all apps
python tools/manage_dependencies.py
```

`tools/manage_dependencies.py` rewrites only the *Version Requirement* column of the dependency matrix above. Update the *Locally Installed Version* column by hand from each `dependencies.lock`, including the rows that come from `common/display_hw`.

### Hardware revisions (interface board)

The interface board revision is a Kconfig choice in `common/hw_revision` (menuconfig: *VX Binocle hardware revision*), shared by `interface_board` and `factory apps/ITF factory app`:

| Revision | Kconfig | Profile | Differences |
| :--- | :--- | :--- | :--- |
| pre-v0.3 | `CONFIG_HW_REV_PRE_V0_3` | `sdkconfig.defaults.prev03` | Coolant and RPM capture GPIOs swapped (4 / 6) |
| v0.3 | `CONFIG_HW_REV_V0_3` (default) | `sdkconfig.defaults.v03` | Reference layout |
| v0.4 | `CONFIG_HW_REV_V0_4` | `sdkconfig.defaults.v04` | v0.3 layout plus an Infineon FM24CL16B I2C FRAM, 2 kB at 0x50 to 0x57 (`CONFIG_HW_HAS_FRAM`) |

C++ code reads the choice through `vx::hw` in `hw_revision.hpp` (`REVISION`, `REVISION_NAME`, `HAS_FRAM`, `isAtLeast()`). Both apps log the revision at boot, and the ITF factory app shows it next to its version.

#### FRAM odometer (v0.4)

`common/fram` holds the FM24CL16B driver (on `esp-idf-lib/i2cdev`, sharing the bus with the ADS1115 and TCA9555) and the odometer record. On a v0.4 image:

- Odometer, trip and the speed pulses not yet added to the odometer are written to the FRAM every odometer cycle (250 ms) when they change. Two 32-byte slots at 0x000 and 0x020 alternate, each with a sequence number and a CRC-32, so a write cut by key-off falls back to the previous slot.
- NVS (`nvs_odo`) becomes the backup, written once per km and on trip reset, instead of every 100 m.
- At boot the FRAM record is used unless NVS is ahead of it (blank, replaced or stale FRAM), in which case the FRAM is reseeded from NVS.
- A missing or failing FRAM steps the board to degraded (no immediate rollback, same rule as the ADC and expander) and the odometer goes back to NVS every 100 m. The usual end-of-boot check applies: a degraded board does not validate a fresh OTA image.
- The ITF factory app reads the same record: the NVS tab shows both slots and a byte map of the FRAM (`GET /api/fram`), odometer and trip edits write NVS and FRAM, and the NVS wipe also erases the FRAM record.

Details, diagrams and the API: [`common/fram/TOO.MD`](common/fram/TOO.MD). The interface board boot sequence, including where the FRAM step sits and how degraded states affect image validation, is in [`interface_board/TOO.MD`](interface_board/TOO.MD#5-boot-sequence).

CI and the build scripts (`tools/build_main_apps.py`, `tools/build_deliveries.py`, both with `--hw`, default all revisions) build the interface board and the ITF factory app once per revision. The scripts build each revision in `build/<hw>` with its own `sdkconfig` (the same folders as the CMake presets) and name the outputs `interface_board_<hw>.bin` and `ITF_<hw>_bennu.bin`. The release assets carry the revision in their names, for example `interface_board_v04_app.bin`, `ITF_factory_app_v04_storage.bin` and `ITF_v04_bennu.bin`. Flash the image that matches the board.

### CMake presets (interface board)

`interface_board` and `factory apps/ITF factory app` have a `CMakePresets.json` with three presets:

- `default`: v0.3 hardware (the Kconfig default), build directory `build/default`.
- `prev03`: hardware older than v0.3. It adds `sdkconfig.defaults.prev03` on top of `sdkconfig.defaults`, build directory `build/prev03`.
- `v04`: v0.4 hardware with the FRAM. It adds `sdkconfig.defaults.v04`, build directory `build/v04`.

Without presets, pick a revision with `idf.py -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.v04" build` after deleting `sdkconfig`.

Each preset keeps its `sdkconfig` in its build directory. After changing `sdkconfig.defaults`, delete `build/<preset>/sdkconfig`, or the old values stay in use.

### Display apps

`left_screen/main` and `right_screen/main` are the same code. The side is chosen with the Kconfig choice `DISPLAY_SIDE` (`CONFIG_LEFT_SIDE_DISPLAY=y` in `left_screen/sdkconfig.defaults`; `right_screen` uses the choice default, the right side). Keep both `main` folders identical.

The display apps' `CMakeLists.txt` make `idf.py flash` write the app to `ota_0` and write a blank `otadata`, so the board still boots the factory app afterwards. Select the new image with `otatool.py switch_ota_partition --slot 0`, or switch partitions from the factory app.

### Host tests

`common/test` holds unit tests for the shared headers that build with the host compiler, no ESP-IDF needed. Run them from the repository root:

```bash
g++ -std=c++17 -Wall -Wextra -Werror -I common common/test/r39_compliance_test.cpp -o /tmp/r39_test && /tmp/r39_test
g++ -std=c++17 -Wall -Wextra -Werror -I common -I common/test/stubs common/test/nvs_settings_test.cpp -o /tmp/nvs_test && /tmp/nvs_test
g++ -std=c++17 -Wall -Wextra -Werror -I common/fram/include common/test/fram_odo_test.cpp -o /tmp/fram_test && /tmp/fram_test
```

> [!TIP]
> When modifying `Kconfig`, `Kconfig.projbuild`, or `sdkconfig.defaults`, always run a full clean build (`idf.py fullclean build` or pass `--clean` to `tools/build_main_apps.py` / `tools/build_deliveries.py`).
