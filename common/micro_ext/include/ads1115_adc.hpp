/**
 * @file ads1115_adc.hpp
 * @brief One ADS1115, single shot at 128 samples per second and 4.096 V full scale. Two chips are two objects.
 *
 * Follows adc_helpers.h of the interface board. Call i2cdev_init() before begin(). Not thread safe: one task owns each object.
 */

#pragma once

#include <cstdint>

#include "driver/gpio.h"
#include "esp_err.h"
#include "i2cdev.h"

namespace vx::ext
{
    class Ads1115Adc
    {
    public:
        Ads1115Adc() = default;
        Ads1115Adc(const Ads1115Adc &) = delete;
        Ads1115Adc &operator=(const Ads1115Adc &) = delete;

        /**
         * @brief Prepares the I2C descriptor and sets the chip up.
         * @return An error when the chip did not answer. It must then not be read: its gain is not the expected one.
         */
        esp_err_t begin(i2c_port_t port, uint8_t address, gpio_num_t sda, gpio_num_t scl);

        /**
         * @brief Converts AIN0 to AIN3 against ground and waits CONVERSION_MS for the result.
         * @return Raw counts, or 0 after an I2C error, which is logged. Use isAnswering() to tell the two apart.
         */
        int16_t measureRaw(uint8_t channel);

        /** Asks the chip for its status register. */
        bool isAnswering();

        /** Same wait as the interface board: 1000 / 128 + 2 */
        static constexpr uint32_t CONVERSION_MS = 1000 / 128 + 2;

    private:
        i2c_dev_t dev = {};
    };
}
