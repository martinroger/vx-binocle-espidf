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

    esp_err_t InputExpander::begin(const Config &newConfig)
    {
        config = newConfig;
        esp_err_t setModeResult;
        if (config.chip == Chip::Tca9554) // Same registers as the TCA9534 that the pca9557 driver supports
        {
            ESP_RETURN_ON_ERROR(pca9557_init_desc(&i2cDevice, config.i2cAddress, config.i2cPort, config.sdaGpio, config.sclGpio),
                                TAG, "descriptor");
            setModeResult = pca9557_port_set_mode(&i2cDevice, 0xFF);
        }
        else
        {
            ESP_RETURN_ON_ERROR(tca95x5_init_desc(&i2cDevice, config.i2cAddress, config.i2cPort, config.sdaGpio, config.sclGpio),
                                TAG, "descriptor");
            setModeResult = tca95x5_port_set_mode(&i2cDevice, 0xFFFF);
        }
        if (setModeResult != ESP_OK)
            ESP_LOGE(TAG, "Could not set the expander pins as inputs: %s", esp_err_to_name(setModeResult));
        return ESP_OK;
    }

    esp_err_t InputExpander::read(uint16_t &pinLevels)
    {
        if (config.chip == Chip::Tca9555)
            return tca95x5_port_read(&i2cDevice, &pinLevels);

        uint8_t eightPinLevels = 0;
        const esp_err_t readResult = pca9557_port_read(&i2cDevice, &eightPinLevels);
        if (readResult == ESP_OK)
            pinLevels = eightPinLevels;
        return readResult;
    }

    esp_err_t InputExpander::attachInterrupt(gpio_num_t interruptGpio, TaskHandle_t taskToNotify, uint32_t minIntervalUs)
    {
        notifiedTask = taskToNotify;
        debounceUs = minIntervalUs;
        gpio_config_t interruptPinConfig = {};
        interruptPinConfig.pin_bit_mask = 1ULL << interruptGpio;
        interruptPinConfig.mode = GPIO_MODE_INPUT;
        interruptPinConfig.pull_up_en = GPIO_PULLUP_ENABLE;
        interruptPinConfig.intr_type = GPIO_INTR_NEGEDGE;
        ESP_RETURN_ON_ERROR(gpio_config(&interruptPinConfig), TAG, "INT pin");

        const esp_err_t installResult = gpio_install_isr_service(ESP_INTR_FLAG_LEVEL3);
        if (installResult != ESP_OK && installResult != ESP_ERR_INVALID_STATE) // Invalid state: already installed
            return installResult;
        return gpio_isr_handler_add(interruptGpio, onInterrupt, this);
    }

    void IRAM_ATTR InputExpander::onInterrupt(void *context)
    {
        auto *expander = static_cast<InputExpander *>(context);
        const int64_t nowUs = esp_timer_get_time();
        if (nowUs - expander->lastInterruptUs <= expander->debounceUs)
            return;
        expander->lastInterruptUs = nowUs;
        BaseType_t higherPriorityTaskWoken = pdFALSE;
        xTaskNotifyFromISR(expander->notifiedTask, 1, eSetValueWithoutOverwrite, &higherPriorityTaskWoken);
        portYIELD_FROM_ISR(higherPriorityTaskWoken);
    }
}
