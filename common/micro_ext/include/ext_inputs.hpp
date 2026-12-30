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
    /**
     * @brief Every input of the board.
     *
     * The value is the bit number in ExtSettings::enabledInputsMask, which is stored in NVS: never renumber, only
     * append.
     */
    enum class InputId : uint8_t
    {
        SenderA = 0, ///< Resistive sender A
        SenderB = 1, ///< Resistive sender B
        Battery = 2, ///< Battery voltage
        Sensor1 = 3, ///< 5 V sensor 1
        Sensor2 = 4, ///< 5 V sensor 2
        Pulse0 = 5,  ///< Pulse input 0
        Pulse1 = 6,  ///< Pulse input 1
        Pulse2 = 7,  ///< Pulse input 2
        Low1 = 8,    ///< Active low input 1
        Low2 = 9,    ///< Active low input 2
        Low3 = 10,   ///< Active low input 3
        Low4 = 11,   ///< Active low input 4
        High1 = 12,  ///< Active high input 1
        High2 = 13,  ///< Active high input 2
        High3 = 14,  ///< Active high input 3
        High4 = 15,  ///< Active high input 4
        Count        ///< Number of inputs, not an input
    };

    inline constexpr int SENDER_COUNT = 2;
    inline constexpr int SENSOR_COUNT = 2;
    inline constexpr int PULSE_COUNT = 3;
    inline constexpr int DIGITAL_COUNT = 8; ///< Low 1 to 4, then High 1 to 4, in expander pin order

    /** @brief Table with every input read. */
    inline constexpr uint32_t ALL_INPUTS_MASK = (1u << static_cast<int>(InputId::Count)) - 1;

    /**
     * @brief Finds an input from its position in a group.
     * @param[in] firstInput First input of the group, for example Pulse0
     * @param[in] offset Position after it, for example 2
     * @return The input, for example Pulse2
     */
    constexpr InputId inputAt(InputId firstInput, int offset)
    {
        return static_cast<InputId>(static_cast<int>(firstInput) + offset);
    }

    /**
     * @brief What the factory app edits and both apps load at boot.
     *
     * The member defaults are those of a blank board: every input read, both sensor supplies off.
     *
     * @note Thread safety: none. Each task works on its own copy.
     */
    struct ExtSettings
    {
        uint32_t enabledInputsMask = ALL_INPUTS_MASK;       ///< Bit per InputId, 1 = read (Default: all inputs)
        bool supplyEnabled[SENSOR_COUNT] = {false, false}; ///< 5 V supply of sensor 1 and 2 (Default: off)

        /** @param[in] otherSettings Settings to compare with @return true when every switch is the same */
        bool operator==(const ExtSettings &otherSettings) const
        {
            for (int sensorIndex = 0; sensorIndex < SENSOR_COUNT; sensorIndex++)
                if (supplyEnabled[sensorIndex] != otherSettings.supplyEnabled[sensorIndex])
                    return false;
            return enabledInputsMask == otherSettings.enabledInputsMask;
        }

        /**
         * @param[in] input Input to look up
         * @return true when @p input is read
         */
        bool isEnabled(InputId input) const { return (enabledInputsMask >> static_cast<int>(input)) & 1u; }

        /**
         * @brief Switches the reading of one input on or off in this copy of the settings.
         * @param[in] input Input to change
         * @param[in] shouldRead true to read it
         */
        void setEnabled(InputId input, bool shouldRead)
        {
            const uint32_t inputBit = 1u << static_cast<int>(input);
            enabledInputsMask = shouldRead ? (enabledInputsMask | inputBit) : (enabledInputsMask & ~inputBit);
        }

        /**
         * @param[in] firstInput First input of a group
         * @param[in] inputCount Number of inputs in the group
         * @return true when at least one input of the group is read
         */
        bool isAnyEnabled(InputId firstInput, int inputCount) const
        {
            for (int offset = 0; offset < inputCount; offset++)
                if (isEnabled(inputAt(firstInput, offset)))
                    return true;
            return false;
        }
    };
}
