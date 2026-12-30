#include "ads1115_adc.hpp"

#include "ads111x.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace vx::ext
{
    static const char *TAG = "ads1115_adc";

    esp_err_t Ads1115Adc::begin(i2c_port_t port, uint8_t address, gpio_num_t sda, gpio_num_t scl)
    {
        ESP_RETURN_ON_ERROR(ads111x_init_desc(&dev, address, port, sda, scl), TAG, "descriptor");
        ESP_RETURN_ON_ERROR(ads111x_set_mode(&dev, ADS111X_MODE_SINGLE_SHOT), TAG, "mode");
        ESP_RETURN_ON_ERROR(ads111x_set_data_rate(&dev, ADS111X_DATA_RATE_128), TAG, "data rate");
        ESP_RETURN_ON_ERROR(ads111x_set_input_mux(&dev, ADS111X_MUX_0_GND), TAG, "mux");
        return ads111x_set_gain(&dev, ADS111X_GAIN_4V096);
    }

    int16_t Ads1115Adc::measureRaw(uint8_t channel)
    {
        if (channel > 3)
        {
            ESP_LOGE(TAG, "Invalid channel %u", channel);
            return 0;
        }
        if (ads111x_set_input_mux(&dev, static_cast<ads111x_mux_t>(ADS111X_MUX_0_GND + channel)) != ESP_OK)
        {
            ESP_LOGE(TAG, "0x%02X: could not switch to channel %u", dev.addr, channel);
            return 0;
        }
        if (ads111x_start_conversion(&dev) != ESP_OK)
        {
            ESP_LOGE(TAG, "0x%02X: could not start a conversion", dev.addr);
            return 0;
        }
        vTaskDelay(pdMS_TO_TICKS(CONVERSION_MS));
        int16_t raw = 0;
        if (ads111x_get_value(&dev, &raw) != ESP_OK)
        {
            ESP_LOGE(TAG, "0x%02X: could not read the result", dev.addr);
            return 0;
        }
        return raw;
    }

    bool Ads1115Adc::isAnswering()
    {
        bool busy = false;
        return ads111x_is_busy(&dev, &busy) == ESP_OK;
    }
}
