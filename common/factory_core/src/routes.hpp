/**
 * @file routes.hpp
 * @brief Handlers of the shared web paths. Internal to factory_core.
 *
 * Every handler runs in the web server task. user_ctx of its path is the FactoryServer.
 */

#pragma once

#include "esp_http_server.h"
#include "factory_server.hpp"

namespace vx::factory::routes
{
    /** @brief Finds the server of a request. @param[in] request Request in progress @return Its FactoryServer */
    inline FactoryServer &serverOf(httpd_req_t *request) { return *static_cast<FactoryServer *>(request->user_ctx); }

    /** @brief GET /version: project, version, build date. @param[in] request Request @return ESP_OK or a send error */
    esp_err_t getVersion(httpd_req_t *request);

    /** @brief GET /partitions: the app in each partition. @param[in] request Request @return ESP_OK or a send error */
    esp_err_t getPartitions(httpd_req_t *request);

    /**
     * @brief GET /prevboot: boot partition, slot the main app last ran from, and the slot to update next.
     * @param[in] request Request
     * @return ESP_OK or a send error
     */
    esp_err_t getPreviousBoot(httpd_req_t *request);

    /**
     * @brief POST /set_boot?target=factory|ota_0|ota_1: selects the boot partition and restarts.
     * @param[in] request Request
     * @return Does not return on success, ESP_FAIL when the partition does not exist or holds no valid app
     */
    esp_err_t postSetBoot(httpd_req_t *request);

    /** @brief POST /reboot: restarts. @param[in] request Request @return Does not return */
    esp_err_t postReboot(httpd_req_t *request);

    /**
     * @brief POST /upload?target=ota_0|ota_1&size=BYTES: writes the body to the partition and selects it for boot.
     * @param[in] request Request
     * @return ESP_OK, or an error after an error reply
     * @note Side effects: occupies the web server task for the whole transfer.
     */
    esp_err_t postUpload(httpd_req_t *request);

    /** @brief GET /nvs/list: every NVS entry. @param[in] request Request @return ESP_OK or a send error */
    esp_err_t getNvsList(httpd_req_t *request);

    /** @brief POST /nvs/wipe: erases every NVS partition. @param[in] request Request @return ESP_OK or a send error */
    esp_err_t postNvsWipe(httpd_req_t *request);
}
