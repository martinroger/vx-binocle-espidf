#include "ads1115_adc.hpp"

#include "ads111x.h"
#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace vx::ext
{
    static const char *TAG = "ads1115_adc";

    // 128 samples per second is 7.8 ms, 8.7 ms with the 10 % tolerance of the chip's clock
    static constexpr uint32_t FIRST_CHECK_MS = 7;
    static constexpr int MAX_CHECKS = 20;

    esp_err_t Ads1115Adc::begin(i2c_port_t port, uint8_t address, gpio_num_t sda, gpio_num_t scl)
    {
        return ads111x_init_desc(&dev, address, port, sda, scl);
    }

    esp_err_t Ads1115Adc::configure()
    {
        ESP_RETURN_ON_ERROR(ads111x_set_mode(&dev, ADS111X_MODE_SINGLE_SHOT), TAG, "mode");
        ESP_RETURN_ON_ERROR(ads111x_set_data_rate(&dev, ADS111X_DATA_RATE_128), TAG, "data rate");
        return ads111x_set_gain(&dev, ADS111X_GAIN_4V096);
    }

    esp_err_t Ads1115Adc::startConversion(uint8_t channel)
    {
        ESP_RETURN_ON_FALSE(channel <= 3, ESP_ERR_INVALID_ARG, TAG, "channel %u", channel);
        esp_err_t err = ESP_OK;
        if (!configured)
            err = configure();
        if (err == ESP_OK)
            err = ads111x_set_input_mux(&dev, static_cast<ads111x_mux_t>(ADS111X_MUX_0_GND + channel));
        if (err == ESP_OK)
            err = ads111x_start_conversion(&dev);
        configured = err == ESP_OK; // After an error the chip may have lost its settings
        return err;
    }

    esp_err_t Ads1115Adc::finishConversion(int16_t &raw)
    {
        vTaskDelay(pdMS_TO_TICKS(FIRST_CHECK_MS));
        for (int i = 0; i < MAX_CHECKS; i++)
        {
            bool busy = true;
            const esp_err_t err = ads111x_is_busy(&dev, &busy);
            if (err != ESP_OK)
            {
                configured = false;
                return err;
            }
            if (!busy)
                return ads111x_get_value(&dev, &raw);
            vTaskDelay(1);
        }
        configured = false;
        return ESP_ERR_TIMEOUT;
    }
}
