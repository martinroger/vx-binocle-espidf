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
    struct PulseReading
    {
        bool hasSignal = false; ///< false after a timeout, or before the first period
        float hz = 0.0f;
        float duty = 0.0f;  ///< 0 to 1, share of the period spent high
        uint32_t count = 0; ///< Rising edges since boot
    };

    class PulseMeter
    {
    public:
        /**
         * @brief Records one edge. Always inlined, so that it runs from IRAM with the capture interrupt.
         *
         * After a stop, the time since the last pulse counts as one long period until the next rising edge.
         * @param rising true for a rising edge
         * @param ticks Capture timer value at the edge. It may wrap: only differences are used.
         */
        __attribute__((always_inline)) void onEdge(bool rising, uint32_t ticks)
        {
            isTimedOut = false;
            if (rising)
            {
                periodTicks = ticks - riseTicks;
                riseTicks = ticks;
                count++;
            }
            else
            {
                highTicks = ticks - riseTicks;
            }
        }

        /** No edge came within the timeout: the input reads 0 Hz and 0 duty until the next edge. */
        __attribute__((always_inline)) void onTimeout() { isTimedOut = true; }

        /** @param clockHz Frequency of the capture timer */
        PulseReading read(uint32_t clockHz) const
        {
            PulseReading r;
            r.count = count;
            if (isTimedOut || periodTicks == 0)
                return r;
            r.hasSignal = true;
            r.hz = static_cast<float>(clockHz) / static_cast<float>(periodTicks);
            r.duty = static_cast<float>(highTicks) / static_cast<float>(periodTicks);
            return r;
        }

        /** Back to the state at boot, for when the input is switched off. The count is kept. */
        void reset()
        {
            isTimedOut = false;
            riseTicks = 0;
            periodTicks = 0;
            highTicks = 0;
        }

    private:
        bool isTimedOut = false;
        uint32_t riseTicks = 0;
        uint32_t periodTicks = 0;
        uint32_t highTicks = 0;
        uint32_t count = 0;
    };
}
