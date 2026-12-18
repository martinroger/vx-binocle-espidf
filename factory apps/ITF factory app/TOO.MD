# ITF Factory App — Theory of Operation

## 1. Architecture Overview

```mermaid
graph TD
    A[Client Browser / Mobile] -->|Wi-Fi SoftAP / HTTP| B(ESP-IDF HTTP Server)
    B -->|REST API GET/POST| C(NVS Storage Engine)
    C -->|Read/Write Key-Values| D[NVS Flash Partition]
    B -->|WebSocket Telemetry| WS(WS Telemetry Task)
    ADC_TASK(Background ADC Task) -->|Lock-Free / Mutex Snapshot| WS
    EXP_TASK(Background IO Expander Task) -->|Lock-Free / Semaphore Snapshot| WS
    INT_PIN[TCA9555 INT Pin] -->|ISR Notification| EXP_TASK
    B -->|Reboot Command| E(Safe Shutdown Controller)
    E -->|GPIO Low| F[5V Power Rail Disconnect]
    E -->|esp_restart| G[MCU Hardware Reset]
```

---

## 2. NVS Calibration Schema & Provisioning Flow

### 2.1 Settings Namespaces (default `nvs` partition)

All names are declared in [`common/nvs_keys.hpp`](../../common/nvs_keys.hpp).

| Namespace | NVS Key | Type | Default | Description |
| :--- | :--- | :--- | :--- | :--- |
| `vx_fuel` | `learn_en` | `u8` | `1` | Enable (`1`) or disable (`0`) dynamic self-learning of full-tank resistance baseline. |
| `vx_fuel` | `full_ohm` | `u16` | `250` | Calibrated/learned sender resistance at 100% full tank ($\Omega$). |
| `vx_fuel` | `low_pct` | `u16` | `20` | Low fuel warning threshold percentage (0–100%). |
| `vx_coolant` | `hot_degc` | `u16` | `106` | Coolant overtemperature threshold (°C). |
| `vx_sys` | `boot_slot` | `i8` | `-1` | Previously active boot partition index (-1 factory, 0 `ota_0`, 1 `ota_1`). |
| `vx_r39` | `en` | `u8` | `0` | ECE R39 speed compliance mode on (`1`) or off (`0`). |
| `vx_r39` | `a_bp` | `u16` | `400` | Speed correction A in basis points added to 1 (0–1000, i.e. 0 to +10 %). `400` gives A = 1.04. |
| `vx_r39` | `b_ckph` | `i16` | `200` | Speed offset B in 0.01 km/h (0–400, i.e. 0 to 4 km/h). |

The R39 limits and the speed formula are shared with the interface board through [`common/r39_compliance.hpp`](../../common/r39_compliance.hpp). The interface board writes the defaults for missing or out-of-range keys at boot; the factory app only writes them on Save.

**Legacy layout.** Older firmware kept these settings in namespace `storage` as `fuel_learn_en`, `fuel_full_r`, `lo_fuel_thr`, `overtemp_th`, `lastPart`, `r39_en`, `r39_a_bp` and `r39_b_ckph`. At boot both the interface board and this app copy any value still under its old name to the new one (only when the new one is empty) and leave the old entry in place, so an older image still finds it. The boot slot is also still written as `storage`/`lastPart` for older factory apps.

### 2.2 Gear Estimator Namespace (`vx_gear`)

| NVS Key | Type | Default | Description |
| :--- | :--- | :--- | :--- |
| `params` | blob | tuned defaults of `vx-gear-estimator` | Versioned, CRC-checked `gear_params_t`. Read and written only through the [`vx-gear-estimator`](https://github.com/martinroger/vx-gear-estimator) API (`gear_params_nvs_load/save/erase`), never by hand. The interface board loads it at boot. |

Both apps must resolve the same `vx-gear-estimator` commit (see each `dependencies.lock`): a blob written by another `gear_params_t` layout is discarded and replaced by the tuned defaults.

### 2.3 Odometer Namespace Keys (`nvs_odo` partition, `storage` namespace)

| NVS Key | Type | Default | Description |
| :--- | :--- | :--- | :--- |
| `odometer_m` | `u32` | `0` | Accumulated vehicle total distance in meters. |
| `trip_m` | `u32` | `0` | Accumulated trip distance in meters. |

On v0.4 boards these keys are the 1 km backup of the FRAM record; the interface board runs from the FRAM unless NVS is ahead. See the [FRAM TOO](../../common/fram/TOO.MD).

---

## 3. REST API Endpoints

### 3.1 Calibration & Settings

- **`GET /calibration`** or **`GET /api/settings`**:
  - **Response (`application/json`)**:
    ```json
    {
      "fuel_learn_en": 1,
      "fuel_full_r": 250,
      "low_fuel_threshold": 20,
      "overtemp_threshold": 106
    }
    ```

- **`POST /set_cal`** or **`POST /api/settings`**:
  - Accepts URL query parameters or JSON body payload:
    - `new_fuel_learn_en` / `fuel_learn_en`: `0`, `1`, `true`, `false`
    - `new_fuel_full_r` / `fuel_full_r`: clamped to `150` to `350` ($\Omega$)
    - `new_low_fuel_threshold` / `low_fuel_threshold` / `lo_fuel_thr`: clamped to `0` to `100` (%)
    - `new_overtemp_threshold` / `overtemp_threshold` / `overtemp_th`: clamped to `0` to `250` (°C)
  - Out-of-range numbers are not rejected: a negative value is made positive, then the value is clamped to the range above and stored.
  - **Response**: HTTP 200 on successful commit, HTTP 400 when no known parameter is present.

### 3.2 Gear Estimator Parameters ([`gear_params_web.hpp`](main/gear_params_web.hpp))

- **`GET /api/gear`**: `gear_params_nvs_load()`, so when nothing valid is stored the tuned defaults are written first.
  - **Response (`application/json`)**:
    ```json
    {
      "source": "nvs",
      "params": { "ratio_mean": [1.016, 1.814, 2.724, 3.761, 4.54], "ratio_var": [...], "min_speed_hz": 18, "gate_mode": 1, "...": "..." },
      "fields": [ { "name": "ratio_mean", "group": "Ratio model", "count": 5, "kind": "float", "min": 0.1, "max": 20, "unit": "speed Hz / RPM Hz" }, "..." ]
    }
    ```
  - `source`: `nvs`, `default` (nothing usable was stored, tuned defaults now written) or `default_unsaved` (NVS write failed, see `nvs_error`).
  - `fields` is the field table of the factory app (names, UI groups, ranges copied from `gear_params_valid()`); the web form is generated from it.
- **`GET /api/gear/defaults`**: `{"params":{...}}` from `gear_params_default_tuned()`. Nothing is stored.
- **`POST /api/gear`**: JSON body `{"params":{...}}`. Fields missing from the body keep their stored value. Each field is range-checked against the table, then the whole block goes through `gear_params_valid()` (which also requires `ratio_mean` to increase from gear 1 to 5) before `gear_params_nvs_save()`.
  - **Response**: HTTP 200 `OK`; HTTP 400 with a message on bad JSON, out-of-range or rejected block (nothing stored); HTTP 500 on NVS error.
- **`POST /api/gear/erase`**: `gear_params_nvs_erase()`. The next load (interface board boot or `GET /api/gear`) re-initialises the blob from the tuned defaults.

```mermaid
sequenceDiagram
    participant UI as Browser (Gear Estimator sub-tab)
    participant FA as HTTP server
    participant C as vx-gear-estimator API
    participant NVS as nvs / vx_gear / params
    UI->>FA: GET /api/gear
    FA->>C: gear_params_nvs_load()
    C->>NVS: read blob (CRC, layout version)
    alt missing, damaged or other layout
        C->>NVS: write tuned defaults
    end
    FA-->>UI: source, params, fields
    UI->>FA: POST /api/gear {params}
    FA->>FA: per-field range check
    FA->>C: gear_params_valid()
    alt rejected
        FA-->>UI: 400 + message (nothing stored)
    else valid
        FA->>C: gear_params_nvs_save()
        C->>NVS: write blob
        FA-->>UI: 200 OK
    end
```

### 3.3 ECE R39 Speed Compliance ([`r39_web.hpp`](main/r39_web.hpp))

- **`GET /api/r39`**: `{"source":"nvs"|"default","enabled":false,"a_pct":4,"a_bp":400,"b_kph":2,"b_ckph":200,"blend_end_kph":10,"limits":{...},"defaults":{...},"preview":[{"v":0,"out":0},...]}`. Missing or out-of-range keys are reported with their defaults (`source: default`); nothing is written. `preview` is the speed sent with the stored A and B, mode forced on, at 0, 2, 5, 10, 20, 40, 80, 120 and 160 km/h.
- **`POST /api/r39`**: JSON body `{"enabled":bool,"a_pct":number,"b_kph":number}`, any field optional (missing fields keep their stored value). `a_pct` must be 0 to 10 and `b_kph` 0 to 4, both with at most 2 decimals; otherwise 400 with a message naming the field and nothing is stored. Stores `r39_en`, `r39_a_bp`, `r39_b_ckph`, commits, and replies with the GET body.
- The blend band end is the factory app's `CONFIG_R39_BLEND_END_KPH`, which must match the interface board's.

### 3.4 Odometer & Trip Management

- **`GET /odometer`**: Returns `{"odometer_m": <u32>, "trip_m": <u32>, "source": "nvs"|"fram"}`: the value the interface board will use at boot (on v0.4, the FRAM record unless NVS is ahead).
- **`POST /set_trip_odo`**: Updates `new_odo` and/or `new_trip`. Starts from the current values (FRAM or NVS, as above), writes both keys to `nvs_odo` and, on v0.4, a new FRAM record. Returns 500 if the FRAM is present but its write fails.
- **`GET /api/fram`** ([`fram_web.hpp`](main/fram_web.hpp)): FRAM status and contents, `{"supported":bool,"present":bool,"size":2048,"active":-1|0|1,"slots":[{"addr","valid","seq","odometer_m","trip_m","pending_pulses"}, ...],"hex":"..."}`. Only `{"supported":false}` on builds without a FRAM.

### 3.5 NVS Dynamic Inspection & Wipe

- **`GET /nvs/list`**: Scans and enumerates all NVS partitions, namespaces, keys, and values dynamically at runtime as JSON.
- **`POST /nvs/wipe`**: Safely erases all NVS partitions (`nvs`, `nvs_odo`) and re-initializes them cleanly without forcing an immediate MCU restart. On v0.4 it also zeroes both FRAM odometer slots, so the interface board does not restore the old odometer.

### 3.6 WebSocket Telemetry & OTA Progress Engine (`/ws`)

- **Telemetry JSON Packet Schema** (broadcast periodically at `CONFIG_FACTORY_WS_REFRESH_RATE_HZ` default 5 Hz):
  ```json
  {
    "type": "telemetry",
    "ios": {
      "ignition": true,
      "hi_beams": false,
      "alternator": true,
      "brake_fluid": false,
      "handbrake": true,
      "oil_press": false,
      "airbag": false,
      "cel": false,
      "turn_r": false,
      "turn_l": false,
      "abs": false,
      "door": false,
      "button": false,
      "backlight": false,
      "coolant_low": false
    },
    "adc_raw": {
      "ch0": 1250,
      "ch1": 3120,
      "ch2": 2048,
      "ch3": 4096
    },
    "adc_phys": {
      "fuel_r": 215.4,
      "fuel_pc": 86.2,
      "fuel_cal": "HIGH",
      "batt_v": 12.60
    },
    "mcpwm": {
      "coolant_hz": 45.2,
      "coolant_duty": 33.5,
      "coolant_c": 88.5,
      "rpm_hz": 830.0,
      "rpm_val": 24900,
      "speed_hz": 60.5,
      "speed_kph": 14.8,
      "speed_r39_kph": 15.7,
      "r39_en": true
    },
    "can_nodes": {
      "ldb": {
        "alive": true,
        "version": "v-.-.-"
      },
      "rdb": {
        "alive": true,
        "version": "v-.-.-"
      }
    }
  }
  ```

- **OTA Progress JSON Packet Schema** (broadcast during `/upload` and `/flash` operations):
  ```json
  {
    "type": "ota_progress",
    "phase": "local_ota",
    "written": 460800,
    "total": 1024000,
    "message": "Flashing local OTA partition..."
  }
  ```
  `phase` is `local_ota` for `/upload` and `can_flash` for `/flash`. Sent by `broadcast_ota_progress()` every 32 KB and at the end; the page computes the percentage from `written` / `total`.

---

## 4. UI Architecture & Navigation

The Factory App interface uses a responsive 4-tab layout built on top of [SimpleCSS](https://simplecss.org/):
1. **Setup & Calibration**, with three sub-tabs:
   - **General**: Fuel self-learning toggle, full-tank resistance, low fuel threshold and coolant overtemperature threshold (form fields `fuel_learn_en`, `fuel_full_r`, `low_fuel_threshold`, `overtemp_threshold`, stored as the `vx_fuel` and `vx_coolant` keys of section 2.1), and live odometer/trip adjustment.
   - **Gear Estimator**: Form generated from the `fields` table of `GET /api/gear`, one card per group (Ratio model, Gating, Filter, Transitions, Clutch drop), with the stored source, *Save to NVS*, *Reload*, *Load tuned defaults* (fills the form only) and *Erase stored copy*. The form is loaded the first time the sub-tab is opened.
   - **Speed (ECE R39)**: Compliance mode checkbox, speed correction A in percent (0 to 10 %) and offset B in km/h (0 to 4 km/h), with the source badge, *Save to NVS*, *Reload*, *Load defaults* (fills the form only) and a preview table (true speed, sent speed, over-read, allowed over-read). Both number fields are checked on every keystroke: empty, non-numeric, negative, exponent, out-of-range or more than 2 decimals is refused with the reason under the fields, the field is outlined, and *Save to NVS* stays disabled. Values are never clamped silently.
2. **IO & Bus Debug**:
   - **Telltales**: 15 telltale status pills updated via TCA9555 expander (including Button, Backlight, and Low Coolant).
   - **ADS1115 ADC Raw Volts & Physical Interpreted Values**: 4 progress meters calibrated to 0–4096 mV (`max="4096"`), displaying un-filtered instant readings alongside fuel sender resistance ($\Omega$), percentage (%), automatic caliber state, and battery voltage (V).
   - **MCPWM Capture Signals & Interpreted Metrics**: Live indicators for Coolant (Duty Cycle % & °C), RPM (Hz & RPM), and Speed (Hz & km/h, plus `R39: <speed> km/h`, the speed the interface board would send with the stored ECE R39 settings, or `R39: off`).
   - **xDB software versions**: Status cards displaying online/offline heartbeats and multiplexed firmware version strings (tag + short SHA commit + dirty indicator, e.g. `v1.4.0-a1b2c3d[-dirty]`, or fallback `v-.-.-`) for Left Display Board (LDB) and Right Display Board (RDB).
3. **OTA & Partitions**:
   - Active boot partition information (`ota_0`, `ota_1`, or `factory`).
   - Local firmware upload (`/upload`) and remote CAN target firmware flash (`/flash`).
   - Real-time animated progress bar with percentage, speed (kB/s), and operation status streamed over WebSocket.
4. **NVS Storage**: Live interactive table listing all active NVS partitions and keys, complete with a safe partition wipe tool (`/nvs/wipe`). Below it, the FRAM card (`/api/fram`) shows both odometer slots decoded, a map of all 2048 bytes and a hex dump.

---

## 5. Provisioning & Safety Sequencing Flow

1. **Boot Initialization**:
   - Initializes NVS (settings namespaces in the default partition, after copying legacy keys, and `storage` in the `nvs_odo` partition).
   - Copies legacy keys with `vx::nvs::migrateLegacyKeys()`, then writes the default of any missing key: `vx_fuel`/`learn_en`, `full_ohm`, `low_pct` and `vx_coolant`/`hot_degc` (`vx::nvs::loadOrInit()`), `vx_sys`/`boot_slot` (`-1`, only when neither it nor the legacy `lastPart` exists), and `odometer_m`, `trip_m` in `nvs_odo`.
   - Initializes I2C bus, TCA9555 IO expander (with optional IRQ on `CONFIG_EXP_INT_PIN`), ADS1115 ADC, the FRAM on v0.4 (`fram_web::init()`, retried by each `/api/fram` call), and MCPWM capture channels.
   - Starts TWAI CAN driver with `dispatch_can_frame` callback for LDB/RDB version and heartbeat monitoring.
   - Spawns background hardware tasks:
     - `adc_processing_task`: Asynchronously samples ADC channels at relaxed intervals (~150ms), performs instantaneous caliber switching with settling delays, and publishes to a protected snapshot buffer.
     - `expander_processing_task`: Periodically polls (200ms) or is immediately woken by the TCA9555 falling-edge interrupt to read discrete inputs into a protected state struct.
   - Launches `ws_telemetry_broadcast_task` running at configured frequency (`CONFIG_FACTORY_WS_REFRESH_RATE_HZ`, default 5 Hz), acting as a pure snapshot emitter decoupled from I2C bus transactions.
2. **Web Portal Interaction**:
   - Embedded static HTML/JS assets (`/spiffs/index.html`) provide controls for real-time calibration parameter adjustments.
   - WebSocket connection automatically establishes on page load (`ws://${window.location.host}/ws`) with auto-reconnect fallback.
3. **Safe Shutdown**:
   - `/set_boot` or `/reboot` disables 5V peripheral rails before initiating MCU reset (`esp_restart()`).

