# Factory app core (`common/factory_core`): Theory of Operation

`common/factory_core` holds what every factory app needs and that no board owns: Wi-Fi access point, mDNS, web server, live WebSocket, firmware update, partitions and NVS pages. The code is taken from the interface board factory app. The [micro ext factory app](../../factory%20apps/micro%20ext%20factory%20app/TOO.MD) is its only user for now.

| File | Contents | ESP-IDF needed |
| :--- | :--- | :--- |
| [`include/factory_server.hpp`](include/factory_server.hpp) | `FactoryConfig`, `FactoryServer`: start-up, live messages, restart | Yes |
| [`include/json_text.hpp`](include/json_text.hpp) | `JsonText`: fixed size text that reports an overflow | No (host-tested) |
| [`src/`](src) | The handlers of the paths below, one file per subject | Yes |
| [`web/`](web) | Style and script shared by the pages | |
| [`project_include.cmake`](project_include.cmake) | `factory_core_create_web_image()`: merges the shared and the app web files into `storage.bin` | |

Host test: [`common/test/ext_factory_json_test.cpp`](../test/ext_factory_json_test.cpp).

---

## 1. Use by an app

1. Add `common/factory_core` to `EXTRA_COMPONENT_DIRS`, and call `factory_core_create_web_image(<web folder>)` in the CMake file of `main`. The folder holds at least `index.html`. A file name that exists on both sides stops the build.
2. Fill a `FactoryConfig`: Wi-Fi and mDNS names, extra paths, and the two callbacks. `beforeRestart` switches the supplies off. `afterNvsErase` drops the settings held in RAM.
3. Call `initNvs()`, then `start()`.
4. In the page, call `startFactoryPage()` once. It fills the `#tab-ota` and `#tab-nvs` sections and hands each live message to the page.

---

## 2. Web paths

| Path | Method | Work |
| :--- | :--- | :--- |
| `/`, `/simple.min.css`, `/factory_core.css`, `/factory_core.js` | GET | Files of the `storage` partition |
| `/ws` | WebSocket | Messages with `"type":"telemetry"` (from the app) or `"type":"ota_progress"` |
| `/version`, `/partitions`, `/prevboot` | GET | Running app, content of each app partition, slot to update next |
| `/upload?target=ota_0\|ota_1&size=BYTES` | POST | Writes the body to the slot and selects it for the next boot |
| `/set_boot?target=factory\|ota_0\|ota_1`, `/reboot` | POST | Calls `beforeRestart`, then restarts |
| `/nvs/list` | GET | Every NVS entry of every partition |
| `/nvs/wipe` | POST | Erases every NVS partition, then calls `afterNvsErase` |

The number of handlers given to the web server is counted from the tables, so a new path never exceeds it.

---

## 3. Firmware update

```mermaid
sequenceDiagram
    participant Browser
    participant Server as Web server task
    participant Flash as OTA slot
    Browser->>Server: POST /upload, target and size
    Server->>Server: check slot name and size
    loop each 4 KB
        Browser->>Server: bytes
        Server->>Server: first 4 KB: find the app description
        Server->>Flash: esp_ota_write
        Server-->>Browser: ota_progress on /ws, every 32 KB
    end
    alt connection lost or write error
        Server->>Flash: esp_ota_abort, the boot slot does not change
    else complete
        Server->>Flash: esp_ota_end checks the image
        Server->>Flash: select the slot for the next boot
        Server-->>Browser: name and version of the new app
    end
```

The update runs in the web server task, so the other paths wait until it ends. Live messages come from another task and continue.

---

## 4. Limits

- The Wi-Fi network is open, as on the interface board.
- A stored string that holds a quote or a backslash is not escaped in `/nvs/list`, as on the interface board.
- A browser that stops reading can block the sending task for 5 seconds.
