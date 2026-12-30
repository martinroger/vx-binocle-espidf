/**
 * @file can_monitor.hpp
 * @brief Starts the CAN controller and counts what it receives, to test the transceiver.
 *
 * Nothing is ever sent, but the controller acknowledges the frames of the other nodes.
 */

#pragma once

#include "esp_err.h"
#include "live_json.hpp"

namespace vx::ext_factory
{
    /**
     * @brief Starts the CAN controller. Call once, at start-up.
     * @return ESP_OK or the driver error
     * @note Side effects: takes over the CAN TX pin, which ExtBoard::holdSafeState() held recessive, and creates the
     *       receive task of twai_daemon.
     */
    esp_err_t startCanMonitor();

    /** @return State of the controller and number of frames received. May be called from any task. */
    CanStatus canStatus();
}
