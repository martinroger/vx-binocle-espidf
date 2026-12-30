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
    /** @brief Position of the range line. */
    enum class SenderRange : uint8_t
    {
        Low, ///< High current, for low resistances
        High ///< Low current, for high resistances and open circuit detection
    };

    /** @brief Who chooses the range. */
    enum class RangeMode : uint8_t
    {
        Auto, ///< Chosen from the measured resistance
        Low,  ///< Held on the low range
        High  ///< Held on the high range
    };

    /** @brief Resistance measured on one range. */
    struct SenderReading
    {
        float resistanceOhm = 0.0f;
        bool isOpen = false;                  ///< Nothing is connected. Only detected on the high range.
        SenderRange range = SenderRange::Low; ///< Range the resistance was measured on
    };

    /**
     * @brief Computes the resistance of one sender and decides when its range must change.
     *
     * @note Thread safety: none. One task owns each object.
     */
    class ResistiveSender
    {
    public:
        /** @brief Factors of the board and thresholds of the range choice. Raw values are ADC counts. */
        struct Config
        {
            float lowRangeFactorOhm;    ///< Resistance for a sender reading equal to the 3V3 reading, low range
            float highRangeFactorOhm;   ///< Same on the high range
            float correctionMultiplier; ///< Applied to both ranges
            float switchToHighOhm;      ///< Auto mode goes to the high range above this
            float switchToLowOhm;       ///< Auto mode goes back below this. Must be lower than switchToHighOhm.
            float openCircuitOhm;       ///< Above this on the high range, nothing is connected
            float referenceMinRaw;      ///< Below this, the 3V3 reading is replaced by referenceDefaultRaw
            float referenceMaxRaw;      ///< Above this too
            float referenceDefaultRaw;  ///< 3V3 reading of an ideal rail
        };

        /**
         * @brief Creates a sender on the low range.
         * @param[in] config Factors and thresholds, copied
         */
        explicit ResistiveSender(const Config &config) : config(config) {}

        /**
         * @brief Computes the resistance for the current range.
         * @param[in] senderRaw ADC counts of the sender. A negative value counts as 0.
         * @param[in] referenceRaw ADC counts of the 3V3 rail, taken at the same gain
         * @return Resistance, open circuit flag and range
         */
        SenderReading evaluate(int16_t senderRaw, int16_t referenceRaw) const
        {
            float validReferenceRaw = referenceRaw;
            if (validReferenceRaw < config.referenceMinRaw || validReferenceRaw > config.referenceMaxRaw)
                validReferenceRaw = config.referenceDefaultRaw;
            const float positiveSenderRaw = senderRaw > 0 ? senderRaw : 0.0f;
            const bool isHighRange = currentRange == SenderRange::High;
            const float rangeFactorOhm = isHighRange ? config.highRangeFactorOhm : config.lowRangeFactorOhm;

            SenderReading reading;
            reading.range = currentRange;
            reading.resistanceOhm = config.correctionMultiplier * rangeFactorOhm * positiveSenderRaw / validReferenceRaw;
            reading.isOpen = isHighRange && reading.resistanceOhm > config.openCircuitOhm;
            return reading;
        }

        /**
         * @brief Chooses the range of the next reading. Does not change the current range.
         * @param[in] reading Last result of evaluate()
         * @param[in] mode Auto, or the range to hold
         * @return The wanted range. When it differs from range(), switch the line and call setRange().
         */
        SenderRange wantedRange(const SenderReading &reading, RangeMode mode) const
        {
            if (mode == RangeMode::Low)
                return SenderRange::Low;
            if (mode == RangeMode::High)
                return SenderRange::High;
            if (reading.range == SenderRange::Low && reading.resistanceOhm > config.switchToHighOhm)
                return SenderRange::High;
            if (reading.range == SenderRange::High && reading.resistanceOhm < config.switchToLowOhm)
                return SenderRange::Low;
            return reading.range;
        }

        /** @return The range that evaluate() uses */
        SenderRange range() const { return currentRange; }

        /**
         * @brief Tells the object that the range line was switched.
         * @param[in] newRange New position of the line
         */
        void setRange(SenderRange newRange) { currentRange = newRange; }

    private:
        Config config;
        SenderRange currentRange = SenderRange::Low;
    };
}
