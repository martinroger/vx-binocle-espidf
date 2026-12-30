/**
 * @file pulse_meter.hpp
 * @brief Turns the edge timestamps of one pulse input into a frequency, a duty cycle and a pulse count.
 *
 * Same arithmetic as mcpwm_capture_helpers.h of the interface board. Plain C++ with no ESP-IDF include, so it runs in
 * host tests. pulse_capture.hpp feeds it from the MCPWM and timeout interrupts.
 */

#pragma once

#include <cstdint>

namespace vx::io
{
    /** @brief Result of one pulse input. */
    struct PulseReading
    {
        bool hasSignal = false;   ///< false after a timeout, or before the first period
        float frequencyHz = 0.0f; ///< Frequency of the last period
        float dutyRatio = 0.0f;   ///< Share of the period spent high, 0 to 1
        uint32_t pulseCount = 0;  ///< Rising edges since boot
    };

    /**
     * @brief Keeps the last edges of one pulse input and computes its frequency and duty cycle.
     *
     * @note Thread safety: none. PulseCapture protects its meter with a spinlock.
     */
    class PulseMeter
    {
    public:
        /**
         * @brief Records one edge.
         *
         * Always inlined, so that it runs from IRAM with the capture interrupt. After a stop, the time since the last
         * pulse counts as one long period until the next rising edge.
         *
         * @param[in] isRising true for a rising edge, false for a falling edge
         * @param[in] timestampTicks Capture timer value at the edge. It may wrap: only differences are used.
         */
        __attribute__((always_inline)) void onEdge(bool isRising, uint32_t timestampTicks)
        {
            isTimedOut = false;
            if (isRising)
            {
                periodTicks = timestampTicks - lastRisingEdgeTicks;
                lastRisingEdgeTicks = timestampTicks;
                pulseCount++;
            }
            else
            {
                highTimeTicks = timestampTicks - lastRisingEdgeTicks;
            }
        }

        /** @brief Records that no edge came within the timeout. The input reads 0 Hz and 0 duty until the next edge. */
        __attribute__((always_inline)) void onTimeout() { isTimedOut = true; }

        /**
         * @brief Computes the frequency and duty cycle of the last period.
         * @param[in] captureClockHz Frequency of the timer that gave the timestamps, in hertz
         * @return The reading. Without a signal, only its pulse count is filled.
         */
        PulseReading read(uint32_t captureClockHz) const
        {
            PulseReading reading;
            reading.pulseCount = pulseCount;
            if (isTimedOut || periodTicks == 0)
                return reading;
            reading.hasSignal = true;
            reading.frequencyHz = static_cast<float>(captureClockHz) / static_cast<float>(periodTicks);
            reading.dutyRatio = static_cast<float>(highTimeTicks) / static_cast<float>(periodTicks);
            return reading;
        }

        /** @brief Goes back to the state at boot, for when the input is switched off. The pulse count is kept. */
        void reset()
        {
            isTimedOut = false;
            lastRisingEdgeTicks = 0;
            periodTicks = 0;
            highTimeTicks = 0;
        }

    private:
        bool isTimedOut = false;          ///< Set by onTimeout(), cleared by the next edge
        uint32_t lastRisingEdgeTicks = 0; ///< Timestamp of the last rising edge
        uint32_t periodTicks = 0;         ///< Time between the last two rising edges
        uint32_t highTimeTicks = 0;       ///< Time between the last rising edge and the falling edge after it
        uint32_t pulseCount = 0;          ///< Rising edges since boot
    };
}
