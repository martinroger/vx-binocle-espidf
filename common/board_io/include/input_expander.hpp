/**
 * @file input_expander.hpp
 * @brief I2C expander used as 8 or 16 inputs, with an optional change interrupt.
 *
 * Follows tca9555_helpers.h of the interface board. Call i2cdev_init() before begin().
 */

#pragma once

#include "driver/gpio.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "i2cdev.h"

namespace vx::io
{
    /**
     * @brief One TCA9554 or TCA9555 with all its pins used as inputs.
     *
     * @note Thread safety: read() may be called from any task, because i2cdev locks the port. Call begin() and
     *       attachInterrupt() once, from one task.
     */
    class InputExpander
    {
    public:
        /** @brief Supported expanders. */
        enum class Chip : uint8_t
        {
            Tca9554, ///< 8 inputs
            Tca9555  ///< 16 inputs
        };

        /** @brief Chip type and I2C wiring. */
        struct Config
        {
            Chip chip = Chip::Tca9554;         ///< Expander type (Default: Tca9554)
            i2c_port_t i2cPort = I2C_NUM_0;    ///< I2C controller (Default: I2C_NUM_0)
            uint8_t i2cAddress = 0x20;         ///< 7-bit address (Default: 0x20, all address pins low)
            gpio_num_t sdaGpio = GPIO_NUM_NC;  ///< Data line
            gpio_num_t sclGpio = GPIO_NUM_NC;  ///< Clock line
        };

        InputExpander() = default;
        InputExpander(const InputExpander &) = delete;
        InputExpander &operator=(const InputExpander &) = delete;

        /**
         * @brief Prepares the I2C descriptor and sets all pins as inputs.
         * @param[in] newConfig Chip type and I2C wiring, copied
         * @return ESP_OK or a descriptor error. A chip that does not answer is only logged, and shows in read().
         */
        esp_err_t begin(const Config &newConfig);

        /**
         * @brief Reads all pins.
         * @param[out] pinLevels Pin levels, bit 0 = P0. Left unchanged on error.
         * @return ESP_OK or an I2C error
         * @note Side effects: releases the INT line of the chip.
         */
        esp_err_t read(uint16_t &pinLevels);

        /**
         * @brief Notifies a task on every falling edge of the INT line, which is open drain.
         * @param[in] interruptGpio GPIO wired to INT. Its internal pull-up is switched on.
         * @param[in] taskToNotify Task that then calls read()
         * @param[in] minIntervalUs Debounce: edges closer than this to the last accepted one are ignored
         * @return ESP_OK or a GPIO driver error
         * @note Side effects: installs the GPIO interrupt service when no one has yet. The interrupt keeps a pointer to
         *       this object, which must therefore never move or be destroyed.
         */
        esp_err_t attachInterrupt(gpio_num_t interruptGpio, TaskHandle_t taskToNotify, uint32_t minIntervalUs);

    private:
        /**
         * @brief INT line interrupt: debounces, then notifies the task.
         * @param[in] context The InputExpander object
         */
        static void onInterrupt(void *context);

        Config config;
        i2c_dev_t i2cDevice = {};
        TaskHandle_t notifiedTask = nullptr;
        uint32_t debounceUs = 0;
        int64_t lastInterruptUs = 0; ///< Only touched by the interrupt
    };
}
