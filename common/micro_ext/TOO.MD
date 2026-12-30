# Micro ext board layer (`common/micro_ext`): Theory of Operation

`common/micro_ext` is the only place that knows the micro ext board: pins, supplies, ADC channels, stored settings and acquisition tasks. The main app and the factory app of the board both use it through one `ExtBoard` object.

| File | Contents | ESP-IDF needed |
| :--- | :--- | :--- |
| [`Kconfig`](Kconfig) | Pins, expander debounce, pulse timeout, core of the tasks | |
| [`include/ext_inputs.hpp`](include/ext_inputs.hpp) | `InputId` and `ExtSettings`: the 16 inputs and the table of those that are read | No (host-tested) |
| [`include/ext_settings.hpp`](include/ext_settings.hpp) | `loadSettings()`, `saveSettings()` | NVS (host-tested with a stub) |
| [`include/ext_scan.hpp`](include/ext_scan.hpp) | ADC channel numbers and the channels of one scan | No (host-tested) |
| [`include/ext_snapshot.hpp`](include/ext_snapshot.hpp) | `SensorSnapshot` and the rules that fill it, `isDegraded()` | No (host-tested) |
| [`include/ads1115_adc.hpp`](include/ads1115_adc.hpp) | `Ads1115Adc`: one ADS1115 | Yes |
| [`include/ext_board.hpp`](include/ext_board.hpp) | `ExtBoard`: start-up, supplies, tasks, snapshot | Yes |

Host test: [`common/test/micro_ext_test.cpp`](../test/micro_ext_test.cpp). Generic drivers: [`common/board_io`](../board_io/TOO.MD).

---

## 1. Hardware

```mermaid
graph LR
    ESP["ESP32-S3"] ---|"I2C: SDA 9, SCL 10"| U11["ADS1115 U11, 0x48<br/>0 sender A, 1 sender B<br/>2 battery, 3 3V3 rail"]
    ESP --- U12["ADS1115 U12, 0x49<br/>0 supply 2, 1 supply 1<br/>2 sensor 2, 3 sensor 1"]
    ESP ---|"INT 11"| EXP["TCA9554, 0x20<br/>P0 to P3 low 1 to 4<br/>P4 to P7 high 1 to 4"]
    PULSE["Pulse 0, 1, 2"] -->|"GPIO 17, 16, 15"| ESP
```

| Output | GPIO | Safe state | Note |
| :--- | :--- | :--- | :--- |
| CAN TX | 47 | High | Recessive |
| Main 5 V | 48 | Low | High = on |
| Sensor supply 1, 2 | 8, 18 | High | **Active low**, and they need the main 5 V |
| Sender A, B range | 6, 7 | Low | High = high range |

All eight digital inputs pull their expander pin low when they are active.

---

## 2. Start-up

```mermaid
sequenceDiagram
    participant App
    participant Board as ExtBoard
    participant Hardware
    participant Tasks as Acquisition tasks
    App->>Board: holdSafeState()
    Board->>Hardware: CAN TX recessive, supplies off, low ranges
    App->>App: loadSettings()
    App->>Board: powerUp(settings)
    Board->>Hardware: main 5 V on, wait 20 ms, enabled sensor supplies on
    App->>Board: startAcquisition()
    Board->>Hardware: set up ADCs, expander, pulse capture
    alt a chip does not answer
        Board->>Board: log it, continue, show it in ChipHealth
    end
    Board->>Tasks: create
    App->>Board: waitFirstSnapshot(timeoutMs)
    Tasks-->>App: true, or false after the timeout
    App->>Board: snapshot()
```

---

## 3. Tasks

| Task | Priority | Period | Work |
| :--- | :--- | :--- | :--- |
| `ADC_ACQ` | 5 | 200 ms pause between scans | U11 then U12, enabled channels from 0 to 3, 9 ms each. Chooses the sender ranges. |
| `EXP_ACQ` | 4 | INT line, and every 200 ms | Reads the expander |
| `PULSE_ACQ` | 4 | 25 ms | Starts or stops the pulse inputs, reads them |

Each task fills its own group of the snapshot, with its own time stamp, under one mutex. The mutex is never held during an I2C access. `CONFIG_EXT_ACQ_CORE_AFFINITY` pins the three tasks to a core. By default they run on either.

When a sender needs the other range, `ADC_ACQ` switches the line, waits 14 ms and reads the sender again, so a snapshot never holds a value from the wrong range.

---

## 4. Settings

| NVS namespace | Key | Type | Meaning | Blank board |
| :--- | :--- | :--- | :--- | :--- |
| `vx_ext` | `inputs_en` | u32 | One bit per `InputId`, 1 = read | All inputs read |
| `vx_ext` | `supply1_en`, `supply2_en` | u8 | 1 = 5 V supply of the sensor on | Off |

`loadSettings()` never writes. `applySettings()` acts in RAM at once. Only the factory app calls `saveSettings()`.

The 3V3 rail and both sensor supplies are measured whatever the table says. Disabled digital inputs are masked, because the expander returns all eight at once.

---

## 5. States and errors

| Case | Result |
| :--- | :--- |
| Input switched off | `Disabled`, never 0 and never a fault |
| ADC channel could not be read | Logged, 0 counts, state `Ok`, as on the interface board. `ChipHealth` tells that the chip is gone. |
| ADC missing at boot | Not read until the next restart |
| Expander could not be read | `Fault`, last level kept, tried again at the next read |
| No pulse for `CONFIG_EXT_PULSE_TIMEOUT_MS` | `NoSignal`, 0 Hz |
| Sender above 3400 ohm on the high range | `OpenCircuit` |
| Sensor supply off | `SupplyOff`, voltage still given |
| Sensor supply on but under 1 V | `Fault` |

`isDegraded()` counts a failing chip only when at least one input that needs it is read.
