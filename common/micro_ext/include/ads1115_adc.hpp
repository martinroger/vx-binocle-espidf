/**
 * @file ads1115_adc.hpp
 * @brief One ADS1115, single shot at 128 samples per second and 4.096 V full scale. Two chips are two objects.
 *
 * Call i2cdev_init() before begin(). Not thread safe: one task owns each object.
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

        /** Prepares the I2C descriptor. Does not talk to the chip. */
        esp_err_t begin(i2c_port_t port, uint8_t address, gpio_num_t sda, gpio_num_t scl);

        /** Starts converting AIN0 to AIN3 against ground. Sets the chip up first when that is still needed. */
        esp_err_t startConversion(uint8_t channel);

        /** Waits for the conversion started last, by asking the chip whether it is done, and reads it. */
        esp_err_t finishConversion(int16_t &raw);

    private:
        esp_err_t configure();

        i2c_dev_t dev = {};
        bool configured = false;
    };
}
