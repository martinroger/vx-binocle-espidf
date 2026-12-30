/**
 * @file pulse_capture.hpp
 * @brief MCPWM capture of one pulse input, with one general purpose timer to detect that pulses stopped.
 *
 * Follows mcpwm_capture_helpers.h of the interface board. The arithmetic lives in pulse_meter.hpp. Each input takes one
 * of the four general purpose timers of the ESP32-S3.
 */

#pragma once

#include "driver/gpio.h"
#include "driver/gptimer.h"
#include "driver/mcpwm_cap.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "pulse_meter.hpp"

namespace vx::io
{
    /**
     * @brief The capture timer shared by up to three PulseCapture channels of one MCPWM group.
     *
     * @note Thread safety: none. Call begin() once, before any PulseCapture uses the timer.
     */
    class PulseCaptureTimer
    {
    public:
        /**
         * @brief Creates, enables and starts the capture timer.
         * @param[in] mcpwmGroup MCPWM group that owns the timer: 0 or 1 on the ESP32-S3
         * @return ESP_OK, or the first error of the MCPWM driver
         * @note Side effects: takes the only capture timer of the group.
         */
        esp_err_t begin(int mcpwmGroup);

        /** @return The driver handle, or nullptr before begin() */
        mcpwm_cap_timer_handle_t handle() const { return timerHandle; }

        /** @return Frequency of the capture timer in hertz, or 0 before begin() */
        uint32_t clockHz() const { return resolutionHz; }

    private:
        mcpwm_cap_timer_handle_t timerHandle = nullptr;
        uint32_t resolutionHz = 0;
    };

    /**
     * @brief One pulse input: measures frequency and duty cycle, and counts pulses.
     *
     * @note Thread safety: read() may be called from any task. begin(), start() and stop() belong to one task.
     */
    class PulseCapture
    {
    public:
        /** @brief Hardware settings of one pulse input. */
        struct Config
        {
            gpio_num_t inputGpio = GPIO_NUM_NC; ///< GPIO of the input. Its internal pull-down is switched on.
            uint32_t timeoutMs = 1000;          ///< Without an edge for this long, the input reads 0 Hz (Default: 1000)
        };

        PulseCapture() = default;
        PulseCapture(const PulseCapture &) = delete;
        PulseCapture &operator=(const PulseCapture &) = delete;

        /**
         * @brief Creates the capture channel and its timeout timer, both stopped.
         * @param[in] captureTimer Timer that has already begun. It must outlive this object.
         * @param[in] config GPIO and timeout
         * @return ESP_OK, ESP_ERR_INVALID_STATE when @p captureTimer has not begun, or a driver error
         * @note Side effects: takes one MCPWM capture channel and one general purpose timer, and registers both
         *       interrupts with a pointer to this object, which must therefore never move or be destroyed.
         */
        esp_err_t begin(const PulseCaptureTimer &captureTimer, const Config &config);

        /**
         * @brief Starts measuring. Does nothing when already running.
         * @return ESP_OK, ESP_ERR_INVALID_STATE before a successful begin(), or a driver error
         */
        esp_err_t start();

        /**
         * @brief Stops measuring and forgets the last period. The pulse count is kept. Does nothing when stopped.
         * @return ESP_OK or a driver error
         */
        esp_err_t stop();

        /** @return true between start() and stop() */
        bool isRunning() const { return running; }

        /** @return Frequency, duty cycle and pulse count at this moment */
        PulseReading read() const;

    private:
        /**
         * @brief Capture interrupt: restarts the timeout timer and records the edge.
         * @param[in] channel Channel that saw the edge. Unused.
         * @param[in] event Edge direction and timestamp
         * @param[in] context The PulseCapture object
         * @return Always false: no task was woken
         */
        static bool onCapture(mcpwm_cap_channel_handle_t channel, const mcpwm_capture_event_data_t *event, void *context);

        /**
         * @brief Timeout interrupt: no edge came within the timeout.
         * @param[in] timer Timer that expired. Unused.
         * @param[in] event Alarm details. Unused.
         * @param[in] context The PulseCapture object
         * @return Always false: no task was woken
         */
        static bool onAlarm(gptimer_handle_t timer, const gptimer_alarm_event_data_t *event, void *context);

        mcpwm_cap_channel_handle_t captureChannel = nullptr;
        gptimer_handle_t timeoutTimer = nullptr; ///< Set back to 0 by every edge
        uint32_t captureClockHz = 0;
        bool running = false;
        mutable portMUX_TYPE meterLock = portMUX_INITIALIZER_UNLOCKED; ///< Both interrupts write to the meter
        PulseMeter meter;
    };
}
