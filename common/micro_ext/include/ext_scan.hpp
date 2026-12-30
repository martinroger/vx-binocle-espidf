/**
 * @file ext_scan.hpp
 * @brief Which ADC channels one scan converts, and in which order.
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

    /** Channels in conversion order. The two chips convert at the same time, step by step. */
    struct ScanPlan
    {
        static constexpr int MAX_STEPS = 5;
        uint8_t u11[MAX_STEPS] = {};
        uint8_t u12[MAX_STEPS] = {};
        int u11Steps = 0;
        int u12Steps = 0;
    };

    /** Each enabled sender is followed by the 3V3 rail it is compared with. 3V3 and the sources are always read. */
    inline ScanPlan planScan(const ExtSettings &s)
    {
        ScanPlan p;
        for (int i = 0; i < SENDER_COUNT; i++)
        {
            if (!s.isEnabled(inputAt(InputId::SenderA, i)))
                continue;
            p.u11[p.u11Steps++] = U11_SENDER[i];
            p.u11[p.u11Steps++] = U11_RAIL_3V3;
        }
        if (p.u11Steps == 0)
            p.u11[p.u11Steps++] = U11_RAIL_3V3;
        if (s.isEnabled(InputId::Battery))
            p.u11[p.u11Steps++] = U11_BATTERY;

        for (int i = 0; i < SENSOR_COUNT; i++)
        {
            p.u12[p.u12Steps++] = U12_SOURCE[i];
            if (s.isEnabled(inputAt(InputId::Sensor1, i)))
                p.u12[p.u12Steps++] = U12_SENSOR[i];
        }
        return p;
    }
}
