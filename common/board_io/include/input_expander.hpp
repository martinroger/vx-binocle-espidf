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

        /**
         * @brief Prepares the I2C descriptor and sets all pins as inputs.
         *
         * Only a descriptor error is returned. A chip that does not answer is logged and shows in read().
         */
        esp_err_t begin(const Config &config);

        /**
         * @brief Reads all pins.
         * @param[out] levels Pin levels, bit 0 = P0. Left unchanged on error.
         */
        esp_err_t read(uint16_t &levels);

        /**
         * @brief Notifies @p task on every falling edge of the INT line.
         *
         * INT is open drain; the internal pull-up is switched on. A read releases the line.
         * @param debounceUs Edges closer than this to the last accepted one are ignored
         */
        esp_err_t attachInterrupt(gpio_num_t intGpio, TaskHandle_t task, uint32_t debounceUs);

    private:
        static void onInterrupt(void *self);

        Config cfg;
        i2c_dev_t dev = {};
        TaskHandle_t notifyTask = nullptr;
        uint32_t debounceUs = 0;
        int64_t lastInterruptUs = 0; // Only touched by the interrupt
    };
}
