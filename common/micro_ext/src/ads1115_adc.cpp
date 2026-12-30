#include "ads1115_adc.hpp"

#include "ads111x.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace vx::ext
{
    static const char *TAG = "ads1115_adc";

    esp_err_t Ads1115Adc::begin(i2c_port_t i2cPort, uint8_t i2cAddress, gpio_num_t sdaGpio, gpio_num_t sclGpio)
    {
        ESP_RETURN_ON_ERROR(ads111x_init_desc(&i2cDevice, i2cAddress, i2cPort, sdaGpio, sclGpio), TAG, "descriptor");
        ESP_RETURN_ON_ERROR(ads111x_set_mode(&i2cDevice, ADS111X_MODE_SINGLE_SHOT), TAG, "mode");
        ESP_RETURN_ON_ERROR(ads111x_set_data_rate(&i2cDevice, ADS111X_DATA_RATE_128), TAG, "data rate");
        ESP_RETURN_ON_ERROR(ads111x_set_input_mux(&i2cDevice, ADS111X_MUX_0_GND), TAG, "mux");
        return ads111x_set_gain(&i2cDevice, ADS111X_GAIN_4V096);
    }

    int16_t Ads1115Adc::measureRaw(uint8_t channel)
    {
        if (channel > 3)
        {
            ESP_LOGE(TAG, "Invalid channel %u", channel);
            return 0;
        }
        const auto channelMux = static_cast<ads111x_mux_t>(ADS111X_MUX_0_GND + channel);
        if (ads111x_set_input_mux(&i2cDevice, channelMux) != ESP_OK)
        {
            ESP_LOGE(TAG, "0x%02X: could not switch to channel %u", i2cDevice.addr, channel);
            return 0;
        }
        if (ads111x_start_conversion(&i2cDevice) != ESP_OK)
        {
            ESP_LOGE(TAG, "0x%02X: could not start a conversion", i2cDevice.addr);
            return 0;
        }
        vTaskDelay(pdMS_TO_TICKS(CONVERSION_MS));
        int16_t adcRaw = 0;
        if (ads111x_get_value(&i2cDevice, &adcRaw) != ESP_OK)
        {
            ESP_LOGE(TAG, "0x%02X: could not read the result", i2cDevice.addr);
            return 0;
        }
        return adcRaw;
    }

    bool Ads1115Adc::isAnswering()
    {
        bool isConverting = false; // Not used: only the answer matters
        return ads111x_is_busy(&i2cDevice, &isConverting) == ESP_OK;
    }
}
