# FRAM (v0.4 interface board) — Theory of Operation

`common/fram` is a header-only component that drives the Infineon **FM24CL16B** fitted on v0.4 interface boards and stores the odometer and trip in it. It is used by the interface board app and by the ITF factory app, and only when `CONFIG_HW_HAS_FRAM` is set (hardware revision v0.4, see `common/hw_revision`). Older revisions compile all of it out.

| File | Contents | ESP-IDF needed |
| :--- | :--- | :--- |
| [`include/fram_odo_record.hpp`](include/fram_odo_record.hpp) | Memory map, 32-byte record, CRC-32, slot selection, boot choice between FRAM and NVS | No (host-tested) |
| [`include/fram_odo_slots.hpp`](include/fram_odo_slots.hpp) | `OdoSlots<Chip>`: dual-slot read, write with read-back, erase | No (host-tested) |
| [`include/fram_fm24cl16b.hpp`](include/fram_fm24cl16b.hpp) | `Fm24cl16b` I2C driver on `esp-idf-lib/i2cdev`, and `Fm24OdoSlots` | Yes |

Users of the component:

- Interface board app: [`interface_board/main/odo_fram.hpp`](../../interface_board/main/odo_fram.hpp) (boot merge, periodic save, NVS backup, fallback).
- ITF factory app: [`factory apps/ITF factory app/main/fram_web.hpp`](../../factory%20apps/ITF%20factory%20app/main/fram_web.hpp) (`GET /api/fram`, edits and wipe).
- Host test: [`common/test/fram_odo_test.cpp`](../test/fram_odo_test.cpp).

---

## 1. Hardware

```mermaid
graph LR
    ESP["ESP32-S3<br/>GPIO3 SDA / GPIO9 SCL"] ---|"I2C, 4k7 pull-ups to 3V3"| BUS(("I2C bus"))
    BUS --- ADC["ADS1115<br/>0x48"]
    BUS --- EXP["TCA9555<br/>0x20"]
    BUS --- FRAM["FM24CL16B (U21)<br/>0x50 to 0x57<br/>WP tied to GND"]
```

| Property | Value | Consequence for the firmware |
| :--- | :--- | :--- |
| Capacity | 2048 bytes, 8 segments of 256 bytes | The odometer uses 64 bytes |
| Addressing | No address pins. Slave address `1010 P2 P1 P0`, P = segment, then a one-byte word address | The chip occupies 0x50 to 0x57; the driver keeps one i2cdev descriptor per segment |
| Sequential access | Runs on across segments, wraps from 0x7FF to 0x000 | A read or write may cross a segment boundary |
| Writes | At bus speed, no busy time, no acknowledge polling | A 32-byte record costs under 1 ms at 400 kHz |
| Endurance / retention | 10^14 cycles, 151 years | Writing every 250 ms is not a wear concern |
| Write protect | WP tied to GND on v0.4 (internal pull-down too) | Always writable |
| Supply | 2.7 to 3.65 V on +3V3 | Same rail as the other I2C chips |

---

## 2. Memory map and record

```mermaid
graph LR
    subgraph seg0["Segment 0 (slave 0x50)"]
        A["0x000 to 0x01F<br/>Odometer slot A"]
        B["0x020 to 0x03F<br/>Odometer slot B"]
        F0["0x040 to 0x0FF<br/>free"]
    end
    subgraph rest["Segments 1 to 7 (0x51 to 0x57)"]
        F1["0x100 to 0x7FF<br/>free (1792 bytes)"]
    end
    A --> B --> F0 --> F1
```

Each slot holds one record, little endian:

| Offset | Size | Field | Meaning |
| :--- | :--- | :--- | :--- |
| 0 | 4 | `magic` | `VXO1` (0x314F5856): record type and layout version 1 |
| 4 | 4 | `seq` | Incremented on every write, compared wrap-safe |
| 8 | 4 | `odometerM` | Odometer in metres |
| 12 | 4 | `tripM` | Trip in metres |
| 16 | 4 | `pendingPulses` | Speed pulses counted but not yet added to the odometer (under 100 m) |
| 20 | 8 | reserved | 0 |
| 28 | 4 | `crc` | CRC-32 (IEEE, reflected) over bytes 0 to 27 |

A slot is **valid** when its magic and CRC match. The **current** record is the valid slot with the higher `seq`. Blank memory (all 0x00 or 0xFF) is never valid.

### 2.1 Why two slots

Every write goes to the slot that does not hold the current record. A write cut by key-off can only damage the slot being written; the other one still holds the previous record.

```mermaid
sequenceDiagram
    participant T as Odometer task
    participant A as Slot A
    participant B as Slot B
    Note over A,B: A holds seq 41 (current), B holds seq 40
    T->>B: write seq 42, then read back
    Note over A,B: B current (seq 42)
    T->>A: write seq 43 ... power lost after 12 bytes
    Note over A,B: A fails CRC, B (seq 42) is still current
    Note over T: Next boot uses seq 42: at most one 250 ms cycle lost
```

---

## 3. API

### 3.1 Driver: `vx::fram::Fm24cl16b`

| Call | Description |
| :--- | :--- |
| `esp_err_t init(i2c_port_t port, gpio_num_t sda, gpio_num_t scl, uint32_t clkHz = 400000)` | Fills the 8 i2cdev descriptors (0x50 to 0x57) and creates their mutexes. Does not touch the bus. Call after `i2cdev_init()`. |
| `bool isPresent() const` | `i2c_dev_check_present()` on 0x50. |
| `esp_err_t read(uint16_t addr, void *buf, size_t len) const` | Sequential read from `addr` (0 to 2047), any length up to the end of the array. |
| `esp_err_t write(uint16_t addr, const void *buf, size_t len) const` | Sequential write, same rules. |

Bus sharing: i2cdev serialises transactions per port, so the FRAM, ADS1115 and TCA9555 never collide.

### 3.2 Odometer store: `vx::fram::OdoSlots<Chip>` (`Fm24OdoSlots` on target)

| Call | Description |
| :--- | :--- |
| `int scan(SlotScan &out)` | Reads and decodes both slots; remembers the current slot and sequence. Call once before `save()`. |
| `int save(OdoRecord &rec)` | Sets `rec.seq` to current + 1, writes the other slot, reads it back. Returns `ERR_VERIFY` (0x109) if the read-back differs. On success the written slot becomes current. |
| `int erase()` | Zeroes both slots (no valid record afterwards). |

Not thread-safe: the interface board serialises calls with a mutex in `odo_fram.hpp`.

### 3.3 Pure helpers (`fram_odo_record.hpp`)

| Item | Description |
| :--- | :--- |
| `OdoRecord`, `encode()`, `decode()`, `crc32()` | Record and its serialisation |
| `SlotScan::newest()`, `nextSlot()`, `isAfter()` | Slot selection, wrap-safe sequence compare |
| `BootChoice chooseAtBoot(bool framValid, const OdoRecord &fram, uint32_t nvsOdometerM, uint32_t nvsTripM)` | Boot merge rule, section 4.2 |

---

## 4. Interface board

### 4.1 Boot sequence

The FRAM step runs inside `app_main()`, after the NVS odometer is read and `i2cdev_init()` succeeds, and **before** `initTwaiOps()` starts the odometer task.

```mermaid
flowchart TD
    S([Power on]) --> N["Read odometer_m and trip_m from nvs_odo"]
    N --> I2C["i2cdev_init()"]
    I2C --> FB{{"odoFramBoot()<br/>v0.4 images only"}}
    FB --> P{"FM24CL16B answers<br/>on 0x50?"}
    P -- no --> F1["smState = DEGRADED (no immediate rollback)<br/>odometer stays on NVS values"]
    P -- yes --> SC["scan() both slots"]
    SC -- bus error --> F1
    SC --> CH{"chooseAtBoot()"}
    CH -- "FRAM valid and FRAM odometer >= NVS" --> UF["Use FRAM: odometer, trip,<br/>add pendingPulses to the speed pulse counter"]
    CH -- "FRAM blank, corrupt or behind NVS" --> UN["Use NVS values, pending = 0"]
    UN --> SEED["save() to seed the FRAM"]
    SEED -- fails --> F1
    SEED -- ok --> ACT
    UF --> ACT["active = true<br/>NVS backup every km"]
    ACT --> REST["ADC, expander, initTwaiOps()<br/>(odometer task starts), MCPWM, button"]
    F1 --> REST
    REST --> V{"smState degraded<br/>(FRAM or any other step)?"}
    V -- no --> VAL["smState = OK<br/>first boot after OTA: mark image valid"]
    V -- yes --> RB["Stay degraded, image not validated:<br/>a fresh OTA image rolls back on the next reboot"]
    VAL --> RUN([Running])
    RB --> RUN
```

The FRAM follows the same rule as the other I2C peripherals: a failure steps to degraded without calling `attemptRollback()`, and the existing end-of-boot check decides validation. On the first boot after an OTA, a degraded board (FRAM included) leaves the image unvalidated, so it rolls back on the next reboot. On later boots, degraded only reports the fault while the odometer keeps running on NVS.

### 4.2 Boot merge rule

| FRAM | NVS | Result | FRAM written |
| :--- | :--- | :--- | :--- |
| Valid, odometer ≥ NVS | any | FRAM odometer, trip and pending pulses | No |
| Valid, odometer < NVS | ahead | NVS odometer and trip, pending 0 | Yes, reseeded (sequence continues) |
| Blank or both slots corrupt | any (0 if empty) | NVS values | Yes, seeded |
| Not answering | any | NVS values | No, board degraded |

The odometer never goes backwards: the larger value always wins. NVS normally lags the FRAM by up to 1 km, so FRAM ahead is the usual case.

### 4.3 Running

```mermaid
stateDiagram-v2
    [*] --> FramActive: odoFramBoot() OK
    [*] --> NvsOnly: no FRAM / boot fault / v0.3 image
    FramActive --> FramActive: every 250 ms cycle,<br/>FRAM write if values changed,<br/>NVS write when a new km starts
    FramActive --> NvsOnly: FRAM write or read-back fails<br/>(NVS caught up at once, degraded)
    NvsOnly --> NvsOnly: NVS write every 100 m
```

Each `ITF_odometer` cycle (250 ms) in `packItfOdometer()`:

1. Convert the speed pulse counter to metres. At 100 m or more, add it to `odometer_m` and `trip_m` and reset the counter. Without an active FRAM, write both to NVS here (the v0.3 behaviour).
2. `odoFramPersist()`: build a record from `odometer_m`, `trip_m` and the current pulse counter. If any value changed since the last save, `save()` it. If `odometer_m / 1000` differs from the last km written to NVS, write `odometer_m` and `trip_m` to `nvs_odo`.
3. Send the `ITF_odometer` frame.

Standing still writes nothing. Trip reset (button held 500 ms) writes `trip_m = 0` to NVS at once and calls `odoFramPersist()`, so the old trip cannot come back from the FRAM.

**Who writes, and when.** There is no FRAM task or timer of its own. The writes ride on the existing `ITF_ODO` task (`packItfOdometer()`, priority 3, pinned to `CONFIG_CAN_CORE_AFFINITY`), which blocks in `ulTaskNotifyTake()` with a 250 ms timeout (`BINOCAN_ITF_ODOMETER_CYCLE_TIME_MS`). Nothing notifies it, so it wakes on the timeout: every 250 ms plus its own run time, not a fixed-rate tick. The FRAM save is synchronous inside that loop: one 33-byte I2C write and one 32-byte read-back, about 2 ms at 400 kHz, while i2cdev's port lock keeps the ADS1115 and TCA9555 tasks off the bus. The only other writer is the trip-reset timer callback (FreeRTOS timer service task), so `odoFramPersist()` takes its own mutex (100 ms timeout; a missed save is retried on the next cycle).

**Sequence overrun.** `seq` is a `uint32_t` that increments on each save. At the maximum of 4 saves per second it wraps after 2^32 / 4 s, about 34 years of continuous driving. The wrap is handled anyway: slots are compared with `isAfter(a, b) = (int32_t)(a - b) > 0`, which stays correct across 0xFFFFFFFF to 0 because the two slots are always one step apart (host test `test_sequence_wrap`). The boot merge compares odometer values, not sequence numbers, so a wrap cannot pick an older distance. `erase()` restarts the sequence at 1.

**Write budget.** NVS distance writes drop from 20 entries per km (odometer and trip every 100 m) to 2 per km. The FRAM takes up to 4 writes per second while driving, far below its endurance.

---

## 5. ITF factory app

The factory app opens the same chip after `i2cdev_init()` (`fram_web::init()`), and keeps NVS and FRAM consistent with what the interface board expects:

| Endpoint | v0.4 behaviour |
| :--- | :--- |
| `GET /api/fram` | `{"supported":true,"present":bool,"size":2048,"active":-1/0/1,"slots":[{addr,valid,seq,odometer_m,trip_m,pending_pulses} x2],"hex":"<4096 hex chars>"}`. Retries detection on each call. On v0.3 builds: `{"supported":false}`. |
| `GET /odometer` | Returns the value the board will use at boot (`chooseAtBoot`), plus `"source":"fram"` or `"nvs"`. |
| `POST /set_trip_odo` | Starts from the merged current values, applies the edit, writes both keys to NVS and a new FRAM record (pending pulses cleared). Fails with 500 if the FRAM is present but the write fails. |
| `POST /nvs/wipe` | Also zeroes both FRAM slots; otherwise the board would restore the old odometer into the wiped NVS. |

The NVS tab has an FRAM card: a table with both slots decoded (current slot marked), a 64 x 32 map of all 2048 bytes (slot A blue, slot B green, darker for the current slot, grey for other non-zero bytes), and a hex dump.

---

## 6. Failure modes

| Failure | Behaviour |
| :--- | :--- |
| Power cut during an FRAM write | Torn slot fails CRC; the other slot is used. At most one 250 ms cycle lost. |
| Power cut during an NVS write | NVS keeps the previous entry; the FRAM is ahead and wins at boot. |
| FRAM missing at boot (v0.4 image) | Degraded, NVS every 100 m. After a fresh OTA the image is not validated (rollback on next reboot). |
| FRAM write fails while running | NVS written at once, then NVS every 100 m, degraded. |
| FRAM blank (new board) or replaced | Seeded from NVS at the first boot. |
| `nvs_odo` erased | FRAM wins at boot, NVS rewritten at the next km. |
| v0.3 image on a v0.4 board | FRAM ignored, NVS every 100 m. |
| v0.4 image on a v0.3 board | No answer at 0x50: degraded, NVS every 100 m; via OTA it rolls back on the next reboot. |

## 7. Tests

```bash
g++ -std=c++17 -Wall -Wextra -Werror -I common/fram/include common/test/fram_odo_test.cpp -o /tmp/fram_test && /tmp/fram_test
```

Covers the CRC check value, encode/decode and every single-bit corruption, blank memory, sequence wrap, slot alternation across a reboot, a write torn after 12 bytes, erase, read errors and all boot-merge cases.
