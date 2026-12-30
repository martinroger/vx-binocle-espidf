/**
 * @file ads1115_adc.hpp
 * @brief One ADS1115, single shot at 128 samples per second and 4.096 V full scale. Two chips are two objects.
 *
 * Follows adc_helpers.h of the interface board. Call i2cdev_init() before begin().
 */

#pragma once

#include <cstdint>

#include "driver/gpio.h"
#include "esp_err.h"
#include "i2cdev.h"

namespace vx::ext
{
    /**
     * @brief Driver of one ADS1115.
     *
     * @note Thread safety: none. A conversion takes several I2C accesses, so one task owns each object. Two objects on
     *       the same bus may belong to different tasks, because i2cdev locks the port.
     */
    class Ads1115Adc
    {
    public:
        /** @brief Wait for one conversion, the same as on the interface board. */
        static constexpr uint32_t CONVERSION_MS = 1000 / 128 + 2;

        Ads1115Adc() = default;
        Ads1115Adc(const Ads1115Adc &) = delete;
        Ads1115Adc &operator=(const Ads1115Adc &) = delete;

        /**
         * @brief Prepares the I2C descriptor and sets the chip up.
         * @param[in] i2cPort I2C controller
         * @param[in] i2cAddress 7-bit address, 0x48 to 0x4B
         * @param[in] sdaGpio Data line
         * @param[in] sclGpio Clock line
         * @return ESP_OK, or an error when the chip did not answer. It must then not be read: its gain is not the
         *         expected one.
         */
        esp_err_t begin(i2c_port_t i2cPort, uint8_t i2cAddress, gpio_num_t sdaGpio, gpio_num_t sclGpio);

        /**
         * @brief Converts one channel against ground.
         * @param[in] channel 0 to 3 for AIN0 to AIN3
         * @return ADC counts, or 0 after an I2C error, which is logged. Use isAnswering() to tell the two apart.
         * @note Side effects: blocks the calling task for CONVERSION_MS.
         */
        int16_t measureRaw(uint8_t channel);

        /** @return true when the chip answers a read of its status register */
        bool isAnswering();

    private:
        i2c_dev_t i2cDevice = {};
    };
}
