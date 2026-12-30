#include "pulse_capture.hpp"

#include "esp_attr.h"
#include "esp_check.h"

namespace vx::io
{
    static const char *TAG = "pulse_capture";

    static constexpr uint32_t TIMEOUT_TIMER_HZ = 100000;

    esp_err_t PulseCaptureTimer::begin(int mcpwmGroup)
    {
        mcpwm_capture_timer_config_t timerConfig = {};
        timerConfig.group_id = mcpwmGroup;
        timerConfig.clk_src = MCPWM_CAPTURE_CLK_SRC_DEFAULT;
        ESP_RETURN_ON_ERROR(mcpwm_new_capture_timer(&timerConfig, &timerHandle), TAG, "new capture timer");
        ESP_RETURN_ON_ERROR(mcpwm_capture_timer_get_resolution(timerHandle, &resolutionHz), TAG, "timer resolution");
        ESP_RETURN_ON_ERROR(mcpwm_capture_timer_enable(timerHandle), TAG, "enable capture timer");
        return mcpwm_capture_timer_start(timerHandle);
    }

    esp_err_t PulseCapture::begin(const PulseCaptureTimer &captureTimer, const Config &config)
    {
        ESP_RETURN_ON_FALSE(captureTimer.handle() != nullptr, ESP_ERR_INVALID_STATE, TAG, "capture timer not started");
        captureClockHz = captureTimer.clockHz();

        mcpwm_capture_channel_config_t channelConfig = {};
        channelConfig.gpio_num = config.inputGpio;
        channelConfig.intr_priority = 1;
        channelConfig.prescale = 1;
        channelConfig.flags.pos_edge = true;
        channelConfig.flags.neg_edge = true;
        ESP_RETURN_ON_ERROR(mcpwm_new_capture_channel(captureTimer.handle(), &channelConfig, &captureChannel), TAG,
                            "new channel");
        ESP_RETURN_ON_ERROR(gpio_pulldown_en(config.inputGpio), TAG, "pull-down");

        mcpwm_capture_event_callbacks_t captureCallbacks = {};
        captureCallbacks.on_cap = onCapture;
        ESP_RETURN_ON_ERROR(mcpwm_capture_channel_register_event_callbacks(captureChannel, &captureCallbacks, this), TAG,
                            "capture callback");

        gptimer_config_t timeoutTimerConfig = {};
        timeoutTimerConfig.clk_src = GPTIMER_CLK_SRC_DEFAULT;
        timeoutTimerConfig.direction = GPTIMER_COUNT_UP;
        timeoutTimerConfig.resolution_hz = TIMEOUT_TIMER_HZ;
        ESP_RETURN_ON_ERROR(gptimer_new_timer(&timeoutTimerConfig, &timeoutTimer), TAG, "new timeout timer");

        gptimer_alarm_config_t alarmConfig = {};
        alarmConfig.alarm_count = static_cast<uint64_t>(config.timeoutMs) * (TIMEOUT_TIMER_HZ / 1000);
        ESP_RETURN_ON_ERROR(gptimer_set_alarm_action(timeoutTimer, &alarmConfig), TAG, "timeout alarm");

        gptimer_event_callbacks_t timeoutCallbacks = {};
        timeoutCallbacks.on_alarm = onAlarm;
        ESP_RETURN_ON_ERROR(gptimer_register_event_callbacks(timeoutTimer, &timeoutCallbacks, this), TAG,
                            "timeout callback");
        return gptimer_enable(timeoutTimer);
    }

    esp_err_t PulseCapture::start()
    {
        ESP_RETURN_ON_FALSE(captureChannel != nullptr && timeoutTimer != nullptr, ESP_ERR_INVALID_STATE, TAG, "not begun");
        if (running)
            return ESP_OK;
        // The timer goes first, because the capture interrupt restarts it
        ESP_RETURN_ON_ERROR(gptimer_set_raw_count(timeoutTimer, 0), TAG, "reset timeout timer");
        ESP_RETURN_ON_ERROR(gptimer_start(timeoutTimer), TAG, "start timeout timer");
        const esp_err_t enableResult = mcpwm_capture_channel_enable(captureChannel);
        if (enableResult != ESP_OK)
        {
            gptimer_stop(timeoutTimer);
            return enableResult;
        }
        running = true;
        return ESP_OK;
    }

    esp_err_t PulseCapture::stop()
    {
        if (!running)
            return ESP_OK;
        ESP_RETURN_ON_ERROR(mcpwm_capture_channel_disable(captureChannel), TAG, "disable channel");
        running = false;
        const esp_err_t timerResult = gptimer_stop(timeoutTimer);
        portENTER_CRITICAL(&meterLock);
        meter.reset();
        portEXIT_CRITICAL(&meterLock);
        return timerResult;
    }

    PulseReading PulseCapture::read() const
    {
        portENTER_CRITICAL(&meterLock);
        const PulseMeter meterCopy = meter;
        portEXIT_CRITICAL(&meterLock);
        return meterCopy.read(captureClockHz);
    }

    bool IRAM_ATTR PulseCapture::onCapture(mcpwm_cap_channel_handle_t, const mcpwm_capture_event_data_t *event, void *context)
    {
        auto *capture = static_cast<PulseCapture *>(context);
        gptimer_stop(capture->timeoutTimer);
        gptimer_set_raw_count(capture->timeoutTimer, 0);
        gptimer_start(capture->timeoutTimer);

        portENTER_CRITICAL_ISR(&capture->meterLock);
        capture->meter.onEdge(event->cap_edge == MCPWM_CAP_EDGE_POS, event->cap_value);
        portEXIT_CRITICAL_ISR(&capture->meterLock);
        return false;
    }

    bool IRAM_ATTR PulseCapture::onAlarm(gptimer_handle_t, const gptimer_alarm_event_data_t *, void *context)
    {
        auto *capture = static_cast<PulseCapture *>(context);
        portENTER_CRITICAL_ISR(&capture->meterLock);
        capture->meter.onTimeout();
        portEXIT_CRITICAL_ISR(&capture->meterLock);
        return false;
    }
}
