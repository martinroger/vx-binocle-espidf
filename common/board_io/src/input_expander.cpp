#include "input_expander.hpp"

#include "esp_attr.h"
#include "esp_check.h"
#include "pca9557.h"
#include "tca95x5.h"

namespace vx::io
{
    static const char *TAG = "input_expander";

    esp_err_t InputExpander::begin(const Config &config)
    {
        cfg = config;
        if (cfg.chip == Chip::Tca9554) // Same registers as the TCA9534 that the pca9557 driver supports
            return pca9557_init_desc(&dev, cfg.address, cfg.port, cfg.sda, cfg.scl);
        return tca95x5_init_desc(&dev, cfg.address, cfg.port, cfg.sda, cfg.scl);
    }

    esp_err_t InputExpander::setAllInputs()
    {
        return cfg.chip == Chip::Tca9554 ? pca9557_port_set_mode(&dev, 0xFF) : tca95x5_port_set_mode(&dev, 0xFFFF);
    }

    esp_err_t InputExpander::read(uint16_t &levels)
    {
        if (!configured)
        {
            ESP_RETURN_ON_ERROR(setAllInputs(), TAG, "set inputs");
            configured = true;
        }

        esp_err_t err;
        uint16_t value = 0;
        if (cfg.chip == Chip::Tca9554)
        {
            uint8_t value8 = 0;
            err = pca9557_port_read(&dev, &value8);
            value = value8;
        }
        else
        {
            err = tca95x5_port_read(&dev, &value);
        }

        if (err != ESP_OK)
        {
            configured = false; // The chip may have lost power
            return err;
        }
        levels = value;
        return ESP_OK;
    }

    esp_err_t InputExpander::attachInterrupt(gpio_num_t intGpio, TaskHandle_t task)
    {
        notifyTask = task;
        gpio_config_t io = {};
        io.pin_bit_mask = 1ULL << intGpio;
        io.mode = GPIO_MODE_INPUT;
        io.pull_up_en = GPIO_PULLUP_ENABLE;
        io.intr_type = GPIO_INTR_NEGEDGE;
        ESP_RETURN_ON_ERROR(gpio_config(&io), TAG, "INT pin");

        const esp_err_t err = gpio_install_isr_service(0);
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) // Invalid state: already installed by someone else
            return err;
        return gpio_isr_handler_add(intGpio, onInterrupt, this);
    }

    void IRAM_ATTR InputExpander::onInterrupt(void *self)
    {
        BaseType_t higherPriorityTaskWoken = pdFALSE;
        vTaskNotifyGiveFromISR(static_cast<InputExpander *>(self)->notifyTask, &higherPriorityTaskWoken);
        portYIELD_FROM_ISR(higherPriorityTaskWoken);
    }
}
