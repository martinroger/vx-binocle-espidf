/**
 * @file main.cpp
 * @brief Factory app of the micro ext board: live readings, input table, firmware update and NVS over Wi-Fi.
 */

#include "can_monitor.hpp"
#include "esp_log.h"
#include "ext_board.hpp"
#include "ext_settings.hpp"
#include "factory_server.hpp"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "inputs_web.hpp"
#include "live_json.hpp"
#include "sdkconfig.h"

namespace
{
    constexpr const char *TAG = "ext_factory";

    constexpr uint32_t LIVE_PERIOD_MS = 1000 / CONFIG_FACTORY_WS_REFRESH_RATE_HZ;
    constexpr uint32_t LIVE_TASK_STACK_BYTES = 4096;
    constexpr UBaseType_t LIVE_TASK_PRIORITY = 3;
    constexpr BaseType_t LIVE_TASK_CORE = CONFIG_FACTORY_WS_CORE_AFFINITY < 0 ? tskNO_AFFINITY : CONFIG_FACTORY_WS_CORE_AFFINITY;

    /** @brief The two objects that the live task needs. */
    struct LiveTaskContext
    {
        vx::ext::ExtBoard &board;
        vx::factory::FactoryServer &server;
    };

    /** @brief Logs a start-up step that failed. The app goes on. @param[in] stepName Step @param[in] stepResult Its result */
    void logStep(const char *stepName, esp_err_t stepResult)
    {
        if (stepResult != ESP_OK)
            ESP_LOGE(TAG, "%s: %s", stepName, esp_err_to_name(stepResult));
    }

    /** @brief Task: sends every reading to the browsers. @param[in] context The LiveTaskContext */
    void liveTask(void *context)
    {
        auto &liveContext = *static_cast<LiveTaskContext *>(context);
        static vx::ext_factory::LiveJson liveJson; // Too large for the stack
        while (true)
        {
            vTaskDelay(pdMS_TO_TICKS(LIVE_PERIOD_MS));
            if (!liveContext.server.hasClients())
                continue;
            const vx::io::RangeMode rangeModes[vx::ext::SENDER_COUNT] = {liveContext.board.rangeMode(0), liveContext.board.rangeMode(1)};
            vx::ext_factory::writeLiveJson(liveContext.board.snapshot(), rangeModes, vx::ext_factory::canStatus(), liveJson);
            if (liveJson.isComplete())
                liveContext.server.broadcastText(liveJson.text());
            else
                ESP_LOGE(TAG, "Live message too long, not sent");
        }
    }
}

extern "C" void app_main(void)
{
    static vx::ext::ExtBoard board;
    logStep("Safe state", board.holdSafeState());

    static const auto inputRoutes = vx::ext_factory::makeInputRoutes(board);
    static vx::factory::FactoryServer server({
        .wifiNamePrefix = "EXT",
        .mdnsHostname = "micro-ext",
        .mdnsInstanceName = "Micro Ext Factory",
        .appRoutes = inputRoutes,
        .beforeRestart = [](void *context) { static_cast<vx::ext::ExtBoard *>(context)->powerDown(); },
        .afterNvsErase = [](void *context) { static_cast<vx::ext::ExtBoard *>(context)->applySettings({}); },
        .callbackContext = &board,
    });
    logStep("NVS", server.initNvs());

    vx::ext::ExtSettings savedSettings;
    logStep("Input table", vx::ext::loadSettings(savedSettings));
    logStep("5 V supplies", board.powerUp(savedSettings));
    logStep("CAN", vx::ext_factory::startCanMonitor());
    logStep("Web server", server.start()); // Before the sensors, so that an update stays possible whatever they do
    logStep("Sensor acquisition", board.startAcquisition());

    static LiveTaskContext liveContext = {board, server};
    if (xTaskCreatePinnedToCore(liveTask, "WS_TELEM", LIVE_TASK_STACK_BYTES, &liveContext, LIVE_TASK_PRIORITY, nullptr,
                                LIVE_TASK_CORE) != pdPASS)
        logStep("Live task", ESP_ERR_NO_MEM);
}
