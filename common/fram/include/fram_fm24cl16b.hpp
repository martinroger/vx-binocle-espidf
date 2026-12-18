/**
 * @file fram_fm24cl16b.hpp
 * @brief Infineon FM24CL16B (16 kbit I2C FRAM) driver on esp-idf-lib/i2cdev, and the dual-slot odometer store on it.
 *
 * The FM24CL16B has no address pins: the slave address is 0x50 | segment, where the segment (0..7) selects a
 * 256-byte block, followed by a one-byte word address. Sequential reads and writes run on across segments and wrap
 * from 0x7FF to 0x000. Writes complete at bus speed (no busy time, no acknowledge polling). WP is tied low on v0.4.
 *
 * The driver shares the I2C port with the ADS1115 and TCA9555 through i2cdev, which serialises access per port.
 * Call i2cdev_init() before init().
 */

#pragma once

#include <cstring>

#include "esp_err.h"
#include "i2cdev.h"

#include "fram_odo_slots.hpp"

namespace vx::fram
{
    class Fm24cl16b
    {
    public:
        /** Base slave address (segment 0). */
        static constexpr uint8_t BASE_ADDRESS = 0x50;
        static constexpr int SEGMENTS = 8;

        /** Describe the chip on @p port. Does not touch the bus. */
        esp_err_t init(i2c_port_t port, gpio_num_t sda, gpio_num_t scl, uint32_t clkHz = 400000)
        {
            for (int s = 0; s < SEGMENTS; ++s)
            {
                i2c_dev_t &d = dev_[s];
                std::memset(&d, 0, sizeof(d));
                d.port = port;
                d.addr = BASE_ADDRESS + s;
                d.cfg.sda_io_num = sda;
                d.cfg.scl_io_num = scl;
                d.cfg.master.clk_speed = clkHz;
                esp_err_t err = i2c_dev_create_mutex(&d);
                if (err != ESP_OK)
                    return err;
            }
            ready_ = true;
            return ESP_OK;
        }

        /** @return true when the chip acknowledges its base address. */
        bool isPresent() const
        {
            return ready_ && i2c_dev_check_present(&dev_[0]) == ESP_OK;
        }

        /** Read @p len bytes from FRAM address @p addr. A read may cross segments. */
        esp_err_t read(uint16_t addr, void *buf, size_t len) const
        {
            if (!ready_)
                return ESP_ERR_INVALID_STATE;
            if (addr + len > SIZE_BYTES || len == 0)
                return ESP_ERR_INVALID_ARG;
            const uint8_t word = static_cast<uint8_t>(addr & 0xFF);
            return i2c_dev_read(&dev_[addr >> 8], &word, 1, buf, len);
        }

        /** Write @p len bytes to FRAM address @p addr. A write may cross segments. */
        esp_err_t write(uint16_t addr, const void *buf, size_t len) const
        {
            if (!ready_)
                return ESP_ERR_INVALID_STATE;
            if (addr + len > SIZE_BYTES || len == 0)
                return ESP_ERR_INVALID_ARG;
            const uint8_t word = static_cast<uint8_t>(addr & 0xFF);
            return i2c_dev_write(&dev_[addr >> 8], &word, 1, buf, len);
        }

    private:
        mutable i2c_dev_t dev_[SEGMENTS] = {};
        bool ready_ = false;
    };

    /** Dual-slot odometer store on the FM24CL16B. */
    using Fm24OdoSlots = OdoSlots<Fm24cl16b>;
}
