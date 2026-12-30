#include "can_monitor.hpp"

#include <atomic>

#include "sdkconfig.h"
#include "twai_daemon.h"

// twai_daemon has its own pin settings, so they must be kept equal to those of the board
static_assert(CONFIG_CAN_TX == CONFIG_EXT_CAN_TX_PIN && CONFIG_CAN_RX == CONFIG_EXT_CAN_RX_PIN);

namespace vx::ext_factory
{
    static std::atomic<uint32_t> receivedFrameCount{0};
    static std::atomic<bool> isControllerStarted{false};

    /** @brief Counts a frame. Runs in the receive task of twai_daemon. @param[in] frame Not used @return ESP_OK */
    static esp_err_t onCanFrame(const twai_frame_t *frame)
    {
        (void)frame;
        receivedFrameCount++;
        return ESP_OK;
    }

    esp_err_t startCanMonitor()
    {
        const esp_err_t startResult = initCAN(onCanFrame);
        isControllerStarted = startResult == ESP_OK;
        return startResult;
    }

    CanStatus canStatus()
    {
        if (!isControllerStarted)
            return {CanState::NotStarted, 0};
        return {g_twai_bus_off ? CanState::BusOff : CanState::Running, receivedFrameCount};
    }
}
