/**
 * @file resistive_sender.hpp
 * @brief Resistance of a sender measured on two current ranges, with automatic range choice.
 *
 * The board feeds the sender with a current set from the 3V3 rail, so the resistance follows the ratio of the sender
 * reading to the 3V3 reading. Plain C++ with no ESP-IDF include, so it runs in host tests. The caller drives the
 * range line and takes the readings.
 */

#pragma once

#include <cstdint>

namespace vx::io
{
    enum class SenderRange : uint8_t
    {
        Low,
        High
    };

    enum class RangeMode : uint8_t
    {
        Auto,
        Low,
        High
    };

    struct SenderReading
    {
        float ohm = 0.0f;
        bool isOpen = false; ///< Only detected on the high range
        SenderRange range = SenderRange::Low;
    };

    class ResistiveSender
    {
    public:
        struct Config
        {
            float kLow;            ///< Ohm per unit of (sender / 3V3) on the low range
            float kHigh;           ///< Same on the high range
            float correction;      ///< Multiplier applied to both
            float switchToHighOhm; ///< Auto mode goes to the high range above this
            float switchToLowOhm;  ///< and back below this. Must be lower than switchToHighOhm.
            float openOhm;         ///< Above this on the high range, nothing is connected
            float refMinRaw;       ///< 3V3 readings outside refMinRaw..refMaxRaw are replaced by refDefaultRaw
            float refMaxRaw;
            float refDefaultRaw;
        };

        explicit ResistiveSender(const Config &config) : cfg(config) {}

        /** Computes the resistance for the current range from raw ADC counts taken at the same gain. */
        SenderReading evaluate(int16_t senderRaw, int16_t refRaw) const
        {
            float ref = refRaw;
            if (ref < cfg.refMinRaw || ref > cfg.refMaxRaw)
                ref = cfg.refDefaultRaw;
            const float sender = senderRaw > 0 ? senderRaw : 0.0f;

            SenderReading r;
            r.range = activeRange;
            r.ohm = cfg.correction * (activeRange == SenderRange::High ? cfg.kHigh : cfg.kLow) * sender / ref;
            r.isOpen = activeRange == SenderRange::High && r.ohm > cfg.openOhm;
            return r;
        }

        /** Range the next reading should use. Differs from range() when the line must be switched. */
        SenderRange wantedRange(const SenderReading &r, RangeMode mode) const
        {
            if (mode == RangeMode::Low)
                return SenderRange::Low;
            if (mode == RangeMode::High)
                return SenderRange::High;
            if (r.range == SenderRange::Low && r.ohm > cfg.switchToHighOhm)
                return SenderRange::High;
            if (r.range == SenderRange::High && r.ohm < cfg.switchToLowOhm)
                return SenderRange::Low;
            return r.range;
        }

        SenderRange range() const { return activeRange; }
        /** Call after the range line was switched. */
        void setRange(SenderRange range) { activeRange = range; }

    private:
        Config cfg;
        SenderRange activeRange = SenderRange::Low;
    };
}
