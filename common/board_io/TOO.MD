# Board drivers (`common/board_io`): Theory of Operation

`common/board_io` holds sensor drivers that are not tied to one board. It knows no pin and reads no `CONFIG_*` option of an app: each class receives a configuration struct. The micro ext board layer ([`common/micro_ext`](../micro_ext/TOO.MD)) is its only user for now.

| File | Contents | ESP-IDF needed |
| :--- | :--- | :--- |
| [`include/pulse_meter.hpp`](include/pulse_meter.hpp) | `PulseMeter`: frequency, duty cycle and pulse count from edge timestamps | No (host-tested) |
| [`include/pulse_capture.hpp`](include/pulse_capture.hpp) | `PulseCaptureTimer`, `PulseCapture`: MCPWM capture and timeout timer around a `PulseMeter` | Yes |
| [`include/resistive_sender.hpp`](include/resistive_sender.hpp) | `ResistiveSender`: resistance on two ranges, range choice, open circuit | No (host-tested) |
| [`include/input_expander.hpp`](include/input_expander.hpp) | `InputExpander`: TCA9554 or TCA9555 used as inputs, with a debounced interrupt | Yes |

Host test: [`common/test/board_io_test.cpp`](../test/board_io_test.cpp).

---

## 1. Pulse inputs

```mermaid
sequenceDiagram
    participant Pin as Input pin
    participant Capture as Capture interrupt
    participant Timer as Timeout timer
    participant Meter as PulseMeter
    participant Task as Calling task
    Pin->>Capture: edge
    Capture->>Timer: back to 0
    Capture->>Meter: onEdge(isRising, timestampTicks)
    Task->>Meter: read()
    Meter-->>Task: frequencyHz, dutyRatio, pulseCount
    Note over Pin,Timer: no edge for timeoutMs
    Timer->>Meter: onTimeout()
    Task->>Meter: read()
    Meter-->>Task: hasSignal = false, 0 Hz
```

- The behaviour is that of `interface_board/main/mcpwm_capture_helpers.h`. After a stop, the time without pulses counts as one long period until the next rising edge.
- Each input takes one MCPWM capture channel and one general purpose timer. The ESP32-S3 has four of these timers.
- Both interrupts run from IRAM. The app must set `CONFIG_GPTIMER_CTRL_FUNC_IN_IRAM`, `CONFIG_MCPWM_ISR_CACHE_SAFE` and `CONFIG_MCPWM_CTRL_FUNC_IN_IRAM`, like the interface board, to keep them working during flash writes.

---

## 2. Resistive senders

`resistanceOhm = correctionMultiplier * range factor * senderRaw / referenceRaw`

- `referenceRaw` is the 3V3 rail measured by the same ADC. Outside its valid limits it is replaced by the value of an ideal rail.
- Auto mode goes to the high range above `switchToHighOhm` and back below `switchToLowOhm`. The gap between the two prevents flapping.
- An open circuit is only detected on the high range.
- The class drives nothing. The caller switches the range line, then calls `setRange()`.

---

## 3. Input expander

- `begin()` sets all pins as inputs once. A chip that does not answer is logged, and `read()` then returns the error.
- The INT line notifies a task, which does the I2C read. Edges closer than the debounce time to the last accepted one are ignored, so the task should also read periodically.
- The TCA9554 has the registers of the TCA9534, which the `pca9557` component supports.
