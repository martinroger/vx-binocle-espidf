/**
 * @file pulse_meter.hpp
 * @brief Turns the edge timestamps of one pulse input into a frequency, a duty cycle and a pulse count.
 *
 * Plain C++ with no ESP-IDF include, so it runs in host tests. pulse_capture.hpp feeds it from the MCPWM interrupt.
 */

#pragma once

#include <cstdint>

namespace vx::io
{
    struct PulseReading
    {
        bool hasSignal = false; ///< false when no full period was seen within the timeout
        float hz = 0.0f;
        float duty = 0.0f;  ///< 0 to 1, share of the period spent high
        uint32_t count = 0; ///< Rising edges since boot
    };

    class PulseMeter
    {
    public:
        explicit PulseMeter(uint32_t timeoutUs = 1000000) : timeoutUs(timeoutUs) {}

        /**
         * @brief Records one edge. Called from the capture interrupt.
         * @param rising true for a rising edge
         * @param ticks Capture timer value at the edge. It may wrap: only differences are used.
         * @param nowUs Time of the edge in microseconds, used for the timeout
         */
        void onEdge(bool rising, uint32_t ticks, int64_t nowUs)
        {
            if (isStale(nowUs))
                forgetPeriod(); // The gap before this edge is not a period
            lastEdgeUs = nowUs;

            if (rising)
            {
                if (hasRise)
                    periodTicks = ticks - riseTicks;
                riseTicks = ticks;
                hasRise = true;
                count++;
            }
            else if (hasRise)
            {
                highTicks = ticks - riseTicks;
            }
        }

        /**
         * @param clockHz Frequency of the capture timer
         * @param nowUs Current time in microseconds
         */
        PulseReading read(uint32_t clockHz, int64_t nowUs) const
        {
            PulseReading r;
            r.count = count;
            if (periodTicks == 0 || isStale(nowUs))
                return r;
            r.hasSignal = true;
            r.hz = static_cast<float>(clockHz) / static_cast<float>(periodTicks);
            r.duty = static_cast<float>(highTicks) / static_cast<float>(periodTicks);
            if (r.duty > 1.0f)
                r.duty = 1.0f;
            return r;
        }

        /** Drops the current period, for example when the input is switched off. The count is kept. */
        void forgetPeriod()
        {
            hasRise = false;
            periodTicks = 0;
            highTicks = 0;
        }

    private:
        bool isStale(int64_t nowUs) const { return nowUs - lastEdgeUs > static_cast<int64_t>(timeoutUs); }

        uint32_t timeoutUs;
        int64_t lastEdgeUs = 0;
        uint32_t riseTicks = 0;
        uint32_t periodTicks = 0;
        uint32_t highTicks = 0;
        uint32_t count = 0;
        bool hasRise = false;
    };
}
