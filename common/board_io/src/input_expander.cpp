#include "input_expander.hpp"

#include "esp_attr.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "pca9557.h"
#include "tca95x5.h"

namespace vx::io
{
    static const char *TAG = "input_expander";

    esp_err_t InputExpander::begin(const Config &config)
    {
        cfg = config;
        esp_err_t modeErr;
        if (cfg.chip == Chip::Tca9554) // Same registers as the TCA9534 that the pca9557 driver supports
        {
            ESP_RETURN_ON_ERROR(pca9557_init_desc(&dev, cfg.address, cfg.port, cfg.sda, cfg.scl), TAG, "descriptor");
            modeErr = pca9557_port_set_mode(&dev, 0xFF);
        }
        else
        {
            ESP_RETURN_ON_ERROR(tca95x5_init_desc(&dev, cfg.address, cfg.port, cfg.sda, cfg.scl), TAG, "descriptor");
            modeErr = tca95x5_port_set_mode(&dev, 0xFFFF);
        }
        if (modeErr != ESP_OK)
            ESP_LOGE(TAG, "Could not set the expander pins as inputs: %s", esp_err_to_name(modeErr));
        return ESP_OK;
    }

    esp_err_t InputExpander::read(uint16_t &levels)
    {
        if (cfg.chip == Chip::Tca9555)
            return tca95x5_port_read(&dev, &levels);

        uint8_t levels8 = 0;
        const esp_err_t err = pca9557_port_read(&dev, &levels8);
        if (err == ESP_OK)
            levels = levels8;
        return err;
    }

    esp_err_t InputExpander::attachInterrupt(gpio_num_t intGpio, TaskHandle_t task, uint32_t debounce)
    {
        notifyTask = task;
        debounceUs = debounce;
        gpio_config_t io = {};
        io.pin_bit_mask = 1ULL << intGpio;
        io.mode = GPIO_MODE_INPUT;
        io.pull_up_en = GPIO_PULLUP_ENABLE;
        io.intr_type = GPIO_INTR_NEGEDGE;
        ESP_RETURN_ON_ERROR(gpio_config(&io), TAG, "INT pin");

        const esp_err_t err = gpio_install_isr_service(ESP_INTR_FLAG_LEVEL3);
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) // Invalid state: already installed by someone else
            return err;
        return gpio_isr_handler_add(intGpio, onInterrupt, this);
    }

    void IRAM_ATTR InputExpander::onInterrupt(void *self)
    {
        auto *expander = static_cast<InputExpander *>(self);
        const int64_t nowUs = esp_timer_get_time();
        if (nowUs - expander->lastInterruptUs <= expander->debounceUs)
            return;
        expander->lastInterruptUs = nowUs;
        BaseType_t higherPriorityTaskWoken = pdFALSE;
        xTaskNotifyFromISR(expander->notifyTask, 1, eSetValueWithoutOverwrite, &higherPriorityTaskWoken);
        portYIELD_FROM_ISR(higherPriorityTaskWoken);
    }
}
