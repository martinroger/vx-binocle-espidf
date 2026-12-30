/**
 * @file ext_inputs.hpp
 * @brief The inputs of the micro ext board and the table that says which of them are read.
 *
 * Plain C++ with no ESP-IDF include, so it runs in host tests.
 */

#pragma once

#include <cstdint>

namespace vx::ext
{
    /** The value is the bit number in ExtSettings::inputsEn, which is stored in NVS: never renumber, only append. */
    enum class InputId : uint8_t
    {
        SenderA = 0,
        SenderB = 1,
        Battery = 2,
        Sensor1 = 3,
        Sensor2 = 4,
        Pulse0 = 5,
        Pulse1 = 6,
        Pulse2 = 7,
        Low1 = 8,
        Low2 = 9,
        Low3 = 10,
        Low4 = 11,
        High1 = 12,
        High2 = 13,
        High3 = 14,
        High4 = 15,
        Count
    };

    inline constexpr int SENDER_COUNT = 2;
    inline constexpr int SENSOR_COUNT = 2;
    inline constexpr int PULSE_COUNT = 3;
    inline constexpr int DIGITAL_COUNT = 8; ///< Low 1 to 4, then High 1 to 4, in expander pin order

    inline constexpr uint32_t ALL_INPUTS = (1u << static_cast<int>(InputId::Count)) - 1;

    /** @return the input @p index places after @p first, for example Pulse0 + 2 = Pulse2. */
    constexpr InputId inputAt(InputId first, int index)
    {
        return static_cast<InputId>(static_cast<int>(first) + index);
    }

    /** What the factory app edits and both apps load at boot. The defaults are those of a blank board. */
    struct ExtSettings
    {
        uint32_t inputsEn = ALL_INPUTS;              ///< Bit per InputId, 1 = read
        bool supplyEn[SENSOR_COUNT] = {false, false}; ///< 5 V supply of sensor 1 and 2

        bool isEnabled(InputId id) const { return (inputsEn >> static_cast<int>(id)) & 1u; }
        void setEnabled(InputId id, bool on)
        {
            const uint32_t bit = 1u << static_cast<int>(id);
            inputsEn = on ? (inputsEn | bit) : (inputsEn & ~bit);
        }
        /** @return true when at least one of @p count inputs from @p first is read. */
        bool anyEnabled(InputId first, int count) const
        {
            for (int i = 0; i < count; i++)
                if (isEnabled(inputAt(first, i)))
                    return true;
            return false;
        }
    };
}
