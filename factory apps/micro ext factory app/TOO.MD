# Micro ext factory app: Theory of Operation

The app joins two components and adds only what is specific to this page:

| Part | Role |
| :--- | :--- |
| [`common/micro_ext`](../../common/micro_ext/TOO.MD) | Pins, supplies, acquisition tasks, stored input table |
| [`common/factory_core`](../../common/factory_core/TOO.MD) | Wi-Fi, web server, firmware update, partitions, NVS |
| [`main/main.cpp`](main/main.cpp) | Start-up order, live task |
| [`main/live_json.hpp`](main/live_json.hpp) | Names of the inputs and JSON texts (host-tested) |
| [`main/inputs_web.cpp`](main/inputs_web.cpp) | Web paths of the input table and of the sender ranges |
| [`main/can_monitor.cpp`](main/can_monitor.cpp) | Counts the CAN frames received |
| [`main/web/index.html`](main/web/index.html) | Page: live inputs, input table |

---

## 1. From a pin to the page

```mermaid
sequenceDiagram
    participant Tasks as Acquisition tasks
    participant Board as ExtBoard
    participant Live as WS_TELEM task
    participant Page as Browser
    Tasks->>Board: readings, at their own pace
    loop CONFIG_FACTORY_WS_REFRESH_RATE_HZ, 5 per second
        Live->>Board: snapshot()
        Live-->>Page: writeLiveJson() on /ws, when a browser is connected
    end
    Page->>Board: POST /api/inputs, one switch
    Board->>Board: applySettings(), in RAM
    Page->>Board: POST /api/inputs, action save
    Board->>Board: saveSettings(), in NVS
```

Values are not filtered. A start-up step that fails is logged and the app goes on, so that an update stays possible.

---

## 2. Web paths of this app

| Path | Method | Body or reply |
| :--- | :--- | :--- |
| `/api/inputs` | GET | `{"is_saved":bool,"inputs":{"sender_a":{"pin":"U11 AIN0","read":true}},"supplies":{"sensor_1":false}}` |
| `/api/inputs` | POST | `{"inputs":{"pulse_2":false}}`, `{"supplies":{"sensor_1":true}}`, `{"action":"save"}` or `{"action":"reload"}`. Replies with the new table. |
| `/api/sender_range` | POST | `{"sender":"sender_a","mode":"auto"}`, mode `auto`, `low` or `high`. In RAM only. |

States in the live message: `not_ready`, `disabled`, `ok`, `fault`, `no_answer` (the ADC of the input is gone), `no_signal`, `open_circuit`, `supply_off`.

---

## 3. Flash layout and Bennu

[`partitionTable.csv`](partitionTable.csv) gives 2 MB to this app, 4 MB to each main app slot and 1 MB to `storage`. It differs from the other boards, so Bennu is built with [`sdkconfig.bennu`](sdkconfig.bennu), which makes it use this table. `EXT_bennu.bin` always holds the whole 1 MB of `storage`: above 2 MB the build warns that it does not fit the factory partition, which is harmless because Bennu runs from an OTA slot.
