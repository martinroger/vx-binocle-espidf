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
    inline constexpr int ADC_CHANNEL_COUNT = 4; ///< Channels of one ADS1115

    /** @name Channels of U11, address 0x48
     *  @{ */
    inline constexpr uint8_t U11_SENDER_CHANNEL[SENDER_COUNT] = {0, 1};
    inline constexpr uint8_t U11_BATTERY_CHANNEL = 2;
    inline constexpr uint8_t U11_RAIL_3V3_CHANNEL = 3;
    /** @} */

    /** @name Channels of U12, address 0x49. The board wires number 2 before number 1.
     *  @{ */
    inline constexpr uint8_t U12_SOURCE_CHANNEL[SENSOR_COUNT] = {1, 0};
    inline constexpr uint8_t U12_SENSOR_CHANNEL[SENSOR_COUNT] = {3, 2};
    /** @} */

    /**
     * @brief Lists the channels of U11 to convert.
     *
     * A scan goes from AIN0 to AIN3 like on the interface board. The 3V3 rail, which both senders are compared with,
     * is always read, once per scan.
     *
     * @param[in] settings Settings in force
     * @return Channel mask, bit 0 = AIN0
     */
    inline uint8_t u11ChannelMask(const ExtSettings &settings)
    {
        uint8_t channelMask = 1u << U11_RAIL_3V3_CHANNEL;
        for (int senderIndex = 0; senderIndex < SENDER_COUNT; senderIndex++)
            if (settings.isEnabled(inputAt(InputId::SenderA, senderIndex)))
                channelMask |= 1u << U11_SENDER_CHANNEL[senderIndex];
        if (settings.isEnabled(InputId::Battery))
            channelMask |= 1u << U11_BATTERY_CHANNEL;
        return channelMask;
    }

    /**
     * @brief Lists the channels of U12 to convert. Both sensor supplies are always read.
     * @param[in] settings Settings in force
     * @return Channel mask, bit 0 = AIN0
     */
    inline uint8_t u12ChannelMask(const ExtSettings &settings)
    {
        uint8_t channelMask = 0;
        for (int sensorIndex = 0; sensorIndex < SENSOR_COUNT; sensorIndex++)
        {
            channelMask |= 1u << U12_SOURCE_CHANNEL[sensorIndex];
            if (settings.isEnabled(inputAt(InputId::Sensor1, sensorIndex)))
                channelMask |= 1u << U12_SENSOR_CHANNEL[sensorIndex];
        }
        return channelMask;
    }
}
