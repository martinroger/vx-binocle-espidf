/**
 * @file input_expander.hpp
 * @brief I2C expander used as 8 or 16 inputs, with an optional change interrupt.
 *
 * Call i2cdev_init() before begin().
 */

#pragma once

#include "driver/gpio.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "i2cdev.h"

namespace vx::io
{
    class InputExpander
    {
    public:
        enum class Chip : uint8_t
        {
            Tca9554, ///< 8 bits
            Tca9555  ///< 16 bits
        };

        struct Config
        {
            Chip chip = Chip::Tca9554;
            i2c_port_t port = I2C_NUM_0;
            uint8_t address = 0x20;
            gpio_num_t sda = GPIO_NUM_NC;
            gpio_num_t scl = GPIO_NUM_NC;
        };

        InputExpander() = default;
        InputExpander(const InputExpander &) = delete;
        InputExpander &operator=(const InputExpander &) = delete;

        /** Prepares the I2C descriptor. Does not talk to the chip, so a missing chip is reported by read(). */
        esp_err_t begin(const Config &config);

        /**
         * @brief Reads all pins. Sets them as inputs first when that has not succeeded yet, or after a failed read.
         * @param[out] levels Pin levels, bit 0 = P0. Left unchanged on error.
         */
        esp_err_t read(uint16_t &levels);

        /**
         * @brief Notifies @p task on every falling edge of the INT line.
         *
         * INT is open drain; the internal pull-up is switched on. A read releases the line.
         */
        esp_err_t attachInterrupt(gpio_num_t intGpio, TaskHandle_t task);

    private:
        static void onInterrupt(void *self);
        esp_err_t setAllInputs();

        Config cfg;
        i2c_dev_t dev = {};
        bool configured = false;
        TaskHandle_t notifyTask = nullptr;
    };
}
