#include "pulse_capture.hpp"

#include "esp_attr.h"
#include "esp_check.h"
#include "esp_timer.h"

namespace vx::io
{
    static const char *TAG = "pulse_capture";

    esp_err_t PulseCaptureTimer::begin(int mcpwmGroup)
    {
        mcpwm_capture_timer_config_t config = {};
        config.group_id = mcpwmGroup;
        config.clk_src = MCPWM_CAPTURE_CLK_SRC_DEFAULT;
        ESP_RETURN_ON_ERROR(mcpwm_new_capture_timer(&config, &timer), TAG, "new capture timer");
        ESP_RETURN_ON_ERROR(mcpwm_capture_timer_get_resolution(timer, &resolutionHz), TAG, "timer resolution");
        ESP_RETURN_ON_ERROR(mcpwm_capture_timer_enable(timer), TAG, "enable capture timer");
        return mcpwm_capture_timer_start(timer);
    }

    esp_err_t PulseCapture::begin(const PulseCaptureTimer &timer, const Config &config)
    {
        ESP_RETURN_ON_FALSE(timer.handle() != nullptr, ESP_ERR_INVALID_STATE, TAG, "capture timer not started");
        clockHz = timer.clockHz();
        meter = PulseMeter(config.timeoutMs * 1000);

        mcpwm_capture_channel_config_t channelConfig = {};
        channelConfig.gpio_num = config.gpio;
        channelConfig.intr_priority = 1;
        channelConfig.prescale = 1;
        channelConfig.flags.pos_edge = true;
        channelConfig.flags.neg_edge = true;
        ESP_RETURN_ON_ERROR(mcpwm_new_capture_channel(timer.handle(), &channelConfig, &channel), TAG, "new channel");
        ESP_RETURN_ON_ERROR(gpio_pulldown_en(config.gpio), TAG, "pull-down");

        mcpwm_capture_event_callbacks_t callbacks = {};
        callbacks.on_cap = onCapture;
        return mcpwm_capture_channel_register_event_callbacks(channel, &callbacks, this);
    }

    esp_err_t PulseCapture::start()
    {
        ESP_RETURN_ON_FALSE(channel != nullptr, ESP_ERR_INVALID_STATE, TAG, "channel not created");
        if (running)
            return ESP_OK;
        ESP_RETURN_ON_ERROR(mcpwm_capture_channel_enable(channel), TAG, "enable channel");
        running = true;
        return ESP_OK;
    }

    esp_err_t PulseCapture::stop()
    {
        if (!running)
            return ESP_OK;
        ESP_RETURN_ON_ERROR(mcpwm_capture_channel_disable(channel), TAG, "disable channel");
        running = false;
        portENTER_CRITICAL(&lock);
        meter.forgetPeriod();
        portEXIT_CRITICAL(&lock);
        return ESP_OK;
    }

    PulseReading PulseCapture::read() const
    {
        portENTER_CRITICAL(&lock);
        const PulseMeter copy = meter;
        portEXIT_CRITICAL(&lock);
        // Taken after the copy, so the last edge is never in the future
        return copy.read(clockHz, esp_timer_get_time());
    }

    bool IRAM_ATTR PulseCapture::onCapture(mcpwm_cap_channel_handle_t, const mcpwm_capture_event_data_t *event, void *self)
    {
        auto *capture = static_cast<PulseCapture *>(self);
        portENTER_CRITICAL_ISR(&capture->lock);
        capture->meter.onEdge(event->cap_edge == MCPWM_CAP_EDGE_POS, event->cap_value, esp_timer_get_time());
        portEXIT_CRITICAL_ISR(&capture->lock);
        return false; // No task was woken
    }
}
