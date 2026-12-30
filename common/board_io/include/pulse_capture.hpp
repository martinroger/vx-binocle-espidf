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
    /** The capture timer shared by up to three PulseCapture channels of one MCPWM group. */
    class PulseCaptureTimer
    {
    public:
        esp_err_t begin(int mcpwmGroup);
        mcpwm_cap_timer_handle_t handle() const { return timer; }
        uint32_t clockHz() const { return resolutionHz; }

    private:
        mcpwm_cap_timer_handle_t timer = nullptr;
        uint32_t resolutionHz = 0;
    };

    class PulseCapture
    {
    public:
        struct Config
        {
            gpio_num_t gpio = GPIO_NUM_NC;
            uint32_t timeoutMs = 1000; ///< Without an edge for this long, the input reads 0 Hz
        };

        PulseCapture() = default;
        PulseCapture(const PulseCapture &) = delete;
        PulseCapture &operator=(const PulseCapture &) = delete;

        /** Creates the channel, stopped. @p timer must already have begun and must outlive this object. */
        esp_err_t begin(const PulseCaptureTimer &timer, const Config &config);
        esp_err_t start();
        esp_err_t stop();
        bool isRunning() const { return running; }

        PulseReading read() const;

    private:
        static bool onCapture(mcpwm_cap_channel_handle_t channel, const mcpwm_capture_event_data_t *event, void *self);

        static bool onAlarm(gptimer_handle_t timer, const gptimer_alarm_event_data_t *event, void *self);

        mcpwm_cap_channel_handle_t channel = nullptr;
        gptimer_handle_t timeoutTimer = nullptr; // Set back to 0 by every edge
        uint32_t clockHz = 0;
        bool running = false;
        mutable portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED; // Meter is written by both interrupts
        PulseMeter meter;
    };
}
