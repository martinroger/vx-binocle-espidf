/**
 * @file factory_server.hpp
 * @brief The part that every factory app shares: Wi-Fi access point, mDNS, web server, live WebSocket, firmware update,
 *        partitions and NVS pages.
 *
 * Taken from the factory app of the interface board. Paths and JSON fields are the same, so the same web code works.
 * Call order at boot: initNvs(), then start().
 */

#pragma once

#include <span>

#include "esp_err.h"
#include "esp_http_server.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

namespace vx::factory
{
    /** @brief What differs from one factory app to the next. The texts must stay valid for the life of the server. */
    struct FactoryConfig
    {
        const char *wifiNamePrefix;       ///< The Wi-Fi name is this, a dash and the end of the MAC address
        const char *mdnsHostname;         ///< The pages are at http://<mdnsHostname>.local
        const char *mdnsInstanceName;     ///< Readable name of the mDNS service
        const char *hardwareRevision = ""; ///< Shown beside the version (Default: empty, not shown)

        std::span<const httpd_uri_t> appRoutes = {};              ///< Extra web paths of the app (Default: none)
        std::span<const char *const> extraNvsPartitions = {};     ///< NVS partitions besides "nvs" (Default: none)

        void (*beforeRestart)(void *callbackContext) = nullptr;   ///< Switches the board's supplies off (Default: none)
        void (*afterNvsErase)(void *callbackContext) = nullptr;   ///< Drops settings held in RAM (Default: none)
        void *callbackContext = nullptr;                          ///< Given to both callbacks (Default: null)
    };

    /**
     * @brief Web server of a factory app. An app creates one, for its whole life.
     *
     * Files are served from the SPIFFS partition "storage", built by factory_core_create_web_image().
     *
     * @note Thread safety: broadcastText(), broadcastUploadProgress() and hasClients() may be called from any task,
     *       not from an interrupt. initNvs() and start() belong to the start-up of the app. The callbacks and the
     *       handlers of appRoutes run in the web server task, one at a time.
     */
    class FactoryServer
    {
    public:
        /** @brief Keeps a copy of the configuration. @param[in] factoryConfig What differs from one app to the next */
        explicit FactoryServer(const FactoryConfig &factoryConfig);
        FactoryServer(const FactoryServer &) = delete;
        FactoryServer &operator=(const FactoryServer &) = delete;

        /**
         * @brief Starts the NVS partitions and records "factory" as boot slot when none was ever recorded.
         * @return ESP_OK or the error of the default partition
         * @note Side effects: erases a partition whose content cannot be used (full, or written by a newer ESP-IDF).
         */
        esp_err_t initNvs();

        /**
         * @brief Mounts the web files, then starts the Wi-Fi access point, mDNS and the web server.
         * @return ESP_OK, or the first error. The Wi-Fi is not started when the web files are missing.
         * @note Side effects: creates the default event loop, the Wi-Fi tasks and the web server task.
         */
        esp_err_t start();

        /** @return true when at least one browser is connected */
        bool hasClients() const;

        /**
         * @brief Sends a text to every browser connected to /ws.
         * @param[in] text Text to send, usually JSON
         * @return ESP_OK, also when nobody is connected, or ESP_ERR_INVALID_STATE before start()
         * @note Side effects: a browser that stopped reading can block the calling task for the send timeout (5 s).
         */
        esp_err_t broadcastText(const char *text);

        /**
         * @brief Tells the browsers how far a firmware update is.
         * @param[in] phase Name of the operation, for example "local_ota"
         * @param[in] writtenBytes Bytes written so far
         * @param[in] totalBytes Size of the image
         * @param[in] message Text shown above the progress bar. No character that JSON escapes.
         */
        void broadcastUploadProgress(const char *phase, size_t writtenBytes, size_t totalBytes, const char *message);

        /** @brief Runs beforeRestart, waits, then restarts the chip. @param[in] delayMs Time for the reply to leave */
        [[noreturn]] void restart(uint32_t delayMs);

        /** @return What differs from one app to the next */
        const FactoryConfig &config() const { return activeConfig; }

    private:
        /** @brief Mounts the "storage" partition. @return ESP_OK or the SPIFFS error */
        static esp_err_t mountWebFiles();
        /** @brief Starts an open access point with four places. @return ESP_OK or the first Wi-Fi error */
        esp_err_t startAccessPoint() const;
        /** @brief Makes the board reachable by name. */
        void startMdns() const;
        /** @brief Starts the web server and registers every path. @return ESP_OK or the first web server error */
        esp_err_t startWebServer();

        const FactoryConfig activeConfig;
        httpd_handle_t serverHandle = nullptr;
        SemaphoreHandle_t sendMutex; ///< Keeps the frames of two tasks from mixing on one connection
    };
}
