# VX Binocle Operational & Architecture Constraints

## 1. Platform & Tooling Constraints

- **Target SoC**: Espressif **ESP32-S3** (dual-core Xtensa LX7, 240 MHz).
- **Target Framework Version**: **ESP-IDF v5.5.5** (CI builds with v5.5.5; the display stack requires >= v5.5.5). Any backward compatibility anterior to v5.5 or future v6.x migrations must be guarded with appropriate preprocessor version checks (`ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 5, 0)`).
- **Build Clean Invariant**: Whenever `Kconfig`, `Kconfig.projbuild`, or `sdkconfig.defaults` are modified, `idf.py fullclean build` must be executed to ensure clean CMake cache re-evaluation.
- **Managed Components Boundary**: The `managed_components/` directory across all subprojects is strictly READ-ONLY. No local patches or modifications are permitted within managed components.

---

## 2. Hardware & Electrical Safety Constraints

- **Strapping Pins (ESP32-S3)**: Avoid using strapping GPIOs (GPIO 0, 3, 45, 46) for critical output functions that could force unwanted boot modes during power transitions.
- **Power Rail Sequencing**: The 5V peripheral step-up/regulator stage must be actively disabled before triggering software reboots to prevent brownout conditions and reverse current flow.
- **MCPWM Low-Side Drive Inversion**: Emulator MCPWM output generators must be inverted at the GPIO matrix to properly sink/switch vehicle pull-up circuits without float states.
- **ADC Voltage Limits**: Internal ESP32-S3 ADCs and ADS1115 external ADCs must be strictly protected via voltage dividers/clamping to avoid exceeding 3.3V reference limits.
- **Hardware v0.3 Pin Alignment**: In Interface Board HW v0.3, PWM Coolant and PWM RPM pins are swapped relative to legacy prototypes. Firmware defaults must reflect the updated board revision.
- **Hardware Revision Selection**: The interface board revision (pre-v0.3, v0.3, v0.4) is the Kconfig choice in `common/hw_revision`. v0.4 is the first revision with an I2C FRAM (Infineon FM24CL16B, 2 kB, answers on 0x50 to 0x57). Code that depends on the revision uses `vx::hw` from `hw_revision.hpp`, never a hard-coded assumption, and CI builds one image per revision.

---

## 3. Software & Real-Time Constraints

- **FreeRTOS Task Core Pinning**:
  - **Display apps**: TWAI/CAN tasks on core 0 (`CONFIG_CAN_CORE_AFFINITY=0`); LVGL task (`CONFIG_LVGL_TASK_CORE_ID`, default 1) and the UI update task on core 1.
  - **Interface board**: does not override `CONFIG_CAN_CORE_AFFINITY`, so the `twai_daemon` default of core 1 applies to the CAN packaging tasks and the MCPWM processor task.
- **Display Stack (LDB & RDB)**: `left_screen` and `right_screen` use [`common/display_hw`](../common/display_hw) on plain `esp_lcd` drivers with `espressif/esp_lvgl_adapter`, which requires ESP-IDF >= 5.5.5. Its I2C peripherals (TCA9554, GT911) use the `i2c_master` driver only; the legacy `driver/i2c.h` driver must not be linked into either display app. RGB bounce buffers stay enabled (64 B data cache line with 80 MHz PSRAM).
- **Task Stack Allocations**: Minimum 4096 bytes allocated to FreeRTOS tasks interacting with C standard library, floating-point math, or logging.
- **TWAI Modern Driver Architecture & Bus-Off Recovery**:
  - The modernized `esp_driver_twai` operates on a zero-copy pointer model; all asynchronous transmissions must utilize persistent descriptor slots (`s_tx_slots` pool managed by `twai_daemon`) with ISR recycling via `on_tx_done` to prevent stack dangling pointer corruptions.
  - The CAN driver handles `TWAI_ERROR_BUS_OFF` and disconnected hardware gracefully via `on_state_change` ISR callbacks triggering non-blocking `twai_node_recover()` without watchdog resets or task hangs.
  - All nodes (including display factory apps) must initialize the TWAI peripheral to hold transceiver TX lines recessive (logic HIGH) preventing floating pin bus disruption.
- **HTTP Server Handler Capacity & WebSocket Support**: Any project registering REST endpoints, static files, and WebSockets must set `httpd_cfg.max_uri_handlers` to at least 16 (exceeding the default of 8) and enable `CONFIG_HTTPD_WS_SUPPORT=y`.
- **Factory WebSocket Broadcast Rates & Caliber Standards**:
  - The Factory App WebSocket broadcast task must run at a user-configurable rate governed by `CONFIG_FACTORY_WS_REFRESH_RATE_HZ` (default 5 Hz) to maintain low latency without overloading the Wi-Fi softAP stack.
  - Raw ADC channel telemetry for ADS1115 external ADC must be reported without smoothing (SMA disabled) and normalized to the hardware input caliber scale of 0–4096 mV (`max="4096"` in UI meter elements) matching the `ADS111X_GAIN_4V096` full-scale calibration range.

---

## 4. OTA & Flash Partition Constraints

- **Partition Layout**: App partitions are 64 KB-aligned. The `factory` partition is 1 MB on every board; `ota_0` and `ota_1` are 2 MB each on the interface board and 6 MB each on the displays (16 MB flash). See each sub-project's `partitionTable.csv`.
- **OTA Flash Write Watchdog Safety**: During in-flight SPI flash sector erasure and write operations (via Web or CAN), the OTA task must yield periodically (`vTaskDelay(1)`) to avoid triggering the Task Watchdog Timer (TWDT).
- **CAN Bus Bandwidth Throttling**: OTA-over-CAN block streaming must observe inter-frame pacing or flow-control ACKs to prevent bus saturation and preserve minimum timing margins for arbitration.
