/**
 * @file ext_scan.hpp
 * @brief Which ADC channels one scan converts.
 *
 * Plain C++ with no ESP-IDF include, so it runs in host tests. This is the only file that knows the channel numbers.
 */

#pragma once

#include <cstdint>

#include "ext_inputs.hpp"

namespace vx::ext
{
    /** U11, address 0x48 */
    inline constexpr uint8_t U11_SENDER[SENDER_COUNT] = {0, 1};
    inline constexpr uint8_t U11_BATTERY = 2;
    inline constexpr uint8_t U11_RAIL_3V3 = 3;
    /** U12, address 0x49. The board wires number 2 before number 1. */
    inline constexpr uint8_t U12_SOURCE[SENSOR_COUNT] = {1, 0};
    inline constexpr uint8_t U12_SENSOR[SENSOR_COUNT] = {3, 2};

    /**
     * @brief Channels of U11 to convert, bit 0 = AIN0. A scan goes from AIN0 to AIN3 like on the interface board.
     *
     * The 3V3 rail, which both senders are compared with, is always read, once per scan.
     */
    inline uint8_t u11Channels(const ExtSettings &s)
    {
        uint8_t mask = 1u << U11_RAIL_3V3;
        for (int i = 0; i < SENDER_COUNT; i++)
            if (s.isEnabled(inputAt(InputId::SenderA, i)))
                mask |= 1u << U11_SENDER[i];
        if (s.isEnabled(InputId::Battery))
            mask |= 1u << U11_BATTERY;
        return mask;
    }

    /** @brief Same for U12. Both sensor supplies are always read. */
    inline uint8_t u12Channels(const ExtSettings &s)
    {
        uint8_t mask = 0;
        for (int i = 0; i < SENSOR_COUNT; i++)
        {
            mask |= 1u << U12_SOURCE[i];
            if (s.isEnabled(inputAt(InputId::Sensor1, i)))
                mask |= 1u << U12_SENSOR[i];
        }
        return mask;
    }
}
