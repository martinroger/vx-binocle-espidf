#include "factory_server.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "esp_check.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_spiffs.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "freertos/task.h"
#include "json_text.hpp"
#include "mdns.h"
#include "nvs_flash.h"
#include "nvs_settings.hpp"
#include "routes.hpp"

namespace vx::factory
{
    static const char *TAG = "factory_server";

    static constexpr size_t WEB_SERVER_STACK_BYTES = 8192;
    static constexpr size_t MAX_CLIENTS = 16;
    static constexpr int8_t FACTORY_BOOT_SLOT = -1;

    namespace
    {
        /** @brief A file of the "storage" partition and how the browser must read it. */
        struct StaticFile
        {
            const char *path;
            const char *contentType;
        };

        constexpr StaticFile INDEX_FILE = {"/spiffs/index.html", "text/html"};
        constexpr StaticFile SIMPLE_CSS_FILE = {"/spiffs/simple.min.css", "text/css"};
        constexpr StaticFile CORE_CSS_FILE = {"/spiffs/factory_core.css", "text/css"};
        constexpr StaticFile CORE_SCRIPT_FILE = {"/spiffs/factory_core.js", "text/javascript"};

        /**
         * @brief Sends a static file. user_ctx of the path is its StaticFile.
         * @param[in] request Request in progress
         * @return ESP_OK, or ESP_FAIL when the file is missing or the browser left
         */
        esp_err_t getStaticFile(httpd_req_t *request)
        {
            const auto &staticFile = *static_cast<const StaticFile *>(request->user_ctx);
            FILE *openFile = fopen(staticFile.path, "r");
            if (openFile == nullptr)
            {
                ESP_LOGE(TAG, "Failed to open %s", staticFile.path);
                httpd_resp_send_err(request, HTTPD_404_NOT_FOUND, "File not found");
                return ESP_FAIL;
            }
            httpd_resp_set_type(request, staticFile.contentType);

            char fileChunk[512];
            size_t chunkBytes = 0;
            esp_err_t sendResult = ESP_OK;
            while (sendResult == ESP_OK && (chunkBytes = fread(fileChunk, 1, sizeof(fileChunk), openFile)) > 0)
                sendResult = httpd_resp_send_chunk(request, fileChunk, static_cast<ssize_t>(chunkBytes));
            fclose(openFile);
            return sendResult == ESP_OK ? httpd_resp_send_chunk(request, nullptr, 0) : ESP_FAIL;
        }

        /**
         * @brief Accepts a WebSocket and drops what the browser sends, which is nothing in normal use.
         * @param[in] request Request in progress
         * @return ESP_OK or a receive error, which closes the connection
         */
        esp_err_t handleLiveSocket(httpd_req_t *request)
        {
            if (request->method == HTTP_GET)
            {
                ESP_LOGI(TAG, "Browser connected to /ws");
                return ESP_OK;
            }
            uint8_t receivedText[64] = {};
            httpd_ws_frame_t receivedFrame = {};
            receivedFrame.type = HTTPD_WS_TYPE_TEXT;
            receivedFrame.payload = receivedText;
            return httpd_ws_recv_frame(request, &receivedFrame, sizeof(receivedText) - 1);
        }

        /**
         * @brief Starts one NVS partition, after erasing it when its content cannot be used.
         * @param[in] partitionLabel Label in the partition table
         * @return ESP_OK or the NVS error
         */
        esp_err_t initNvsPartition(const char *partitionLabel)
        {
            esp_err_t initResult = nvs_flash_init_partition(partitionLabel);
            if (initResult == ESP_ERR_NVS_NO_FREE_PAGES || initResult == ESP_ERR_NVS_NEW_VERSION_FOUND)
            {
                ESP_LOGE(TAG, "NVS partition %s cannot be used (%s), erasing it", partitionLabel, esp_err_to_name(initResult));
                nvs_flash_erase_partition(partitionLabel);
                initResult = nvs_flash_init_partition(partitionLabel);
            }
            if (initResult != ESP_OK)
                ESP_LOGE(TAG, "Cannot start NVS partition %s: %s", partitionLabel, esp_err_to_name(initResult));
            return initResult;
        }
    }

    FactoryServer::FactoryServer(const FactoryConfig &factoryConfig)
        : activeConfig(factoryConfig), sendMutex(xSemaphoreCreateMutex())
    {
        configASSERT(sendMutex != nullptr);
    }

    // ---- Start-up ----

    esp_err_t FactoryServer::initNvs()
    {
        const esp_err_t defaultResult = initNvsPartition(NVS_DEFAULT_PART_NAME);
        for (const char *partitionLabel : activeConfig.extraNvsPartitions)
            initNvsPartition(partitionLabel);

        int8_t bootSlot = FACTORY_BOOT_SLOT;
        if (vx::nvs::readBootSlot(bootSlot) != ESP_OK)
            vx::nvs::recordBootSlot(FACTORY_BOOT_SLOT);
        return defaultResult;
    }

    esp_err_t FactoryServer::start()
    {
        ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "network interface");
        ESP_RETURN_ON_ERROR(esp_event_loop_create_default(), TAG, "event loop");
        ESP_RETURN_ON_ERROR(mountWebFiles(), TAG, "web files");
        ESP_RETURN_ON_ERROR(startAccessPoint(), TAG, "Wi-Fi access point");
        startMdns();
        return startWebServer();
    }

    esp_err_t FactoryServer::mountWebFiles()
    {
        const esp_vfs_spiffs_conf_t mountConfig = {
            .base_path = "/spiffs", .partition_label = "storage", .max_files = 5, .format_if_mount_failed = true};
        return esp_vfs_spiffs_register(&mountConfig);
    }

    esp_err_t FactoryServer::startAccessPoint() const
    {
        esp_netif_create_default_wifi_ap();
        const wifi_init_config_t driverConfig = WIFI_INIT_CONFIG_DEFAULT();
        ESP_RETURN_ON_ERROR(esp_wifi_init(&driverConfig), TAG, "Wi-Fi driver");

        uint8_t macAddress[6] = {};
        ESP_RETURN_ON_ERROR(esp_read_mac(macAddress, ESP_MAC_WIFI_STA), TAG, "MAC address");
        char networkName[32];
        snprintf(networkName, sizeof(networkName), "%s-%02X%02X%02X", activeConfig.wifiNamePrefix, macAddress[3],
                 macAddress[4], macAddress[5]);

        wifi_config_t accessPointConfig = {};
        accessPointConfig.ap.ssid_len = static_cast<uint8_t>(strlen(networkName));
        memcpy(accessPointConfig.ap.ssid, networkName, accessPointConfig.ap.ssid_len);
        accessPointConfig.ap.max_connection = 4;
        accessPointConfig.ap.authmode = WIFI_AUTH_OPEN;
        ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_AP), TAG, "Wi-Fi mode");
        ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_AP, &accessPointConfig), TAG, "Wi-Fi settings");
        ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "Wi-Fi start");
        ESP_LOGI(TAG, "Wi-Fi network %s started", networkName);
        return ESP_OK;
    }

    void FactoryServer::startMdns() const
    {
        if (mdns_init() != ESP_OK || mdns_hostname_set(activeConfig.mdnsHostname) != ESP_OK ||
            mdns_instance_name_set(activeConfig.mdnsInstanceName) != ESP_OK)
            ESP_LOGW(TAG, "mDNS could not start, use the IP address");
    }

    esp_err_t FactoryServer::startWebServer()
    {
        const auto fileRoute = [](const char *uri, const StaticFile &staticFile) {
            return httpd_uri_t{.uri = uri,
                               .method = HTTP_GET,
                               .handler = getStaticFile,
                               .user_ctx = const_cast<StaticFile *>(&staticFile)};
        };
        const auto coreRoute = [this](const char *uri, httpd_method_t method, esp_err_t (*handler)(httpd_req_t *)) {
            return httpd_uri_t{.uri = uri, .method = method, .handler = handler, .user_ctx = this};
        };
        const httpd_uri_t coreRoutes[] = {
            fileRoute("/", INDEX_FILE),
            fileRoute("/simple.min.css", SIMPLE_CSS_FILE),
            fileRoute("/factory_core.css", CORE_CSS_FILE),
            fileRoute("/factory_core.js", CORE_SCRIPT_FILE),
            coreRoute("/version", HTTP_GET, routes::getVersion),
            coreRoute("/partitions", HTTP_GET, routes::getPartitions),
            coreRoute("/prevboot", HTTP_GET, routes::getPreviousBoot),
            coreRoute("/set_boot", HTTP_POST, routes::postSetBoot),
            coreRoute("/reboot", HTTP_POST, routes::postReboot),
            coreRoute("/upload", HTTP_POST, routes::postUpload),
            coreRoute("/nvs/list", HTTP_GET, routes::getNvsList),
            coreRoute("/nvs/wipe", HTTP_POST, routes::postNvsWipe),
            {.uri = "/ws", .method = HTTP_GET, .handler = handleLiveSocket, .user_ctx = nullptr, .is_websocket = true},
        };

        httpd_config_t serverConfig = HTTPD_DEFAULT_CONFIG();
        serverConfig.max_uri_handlers = static_cast<uint16_t>(std::size(coreRoutes) + activeConfig.appRoutes.size());
        serverConfig.stack_size = WEB_SERVER_STACK_BYTES;
        httpd_handle_t newServer = nullptr;
        ESP_RETURN_ON_ERROR(httpd_start(&newServer, &serverConfig), TAG, "web server");
        for (const httpd_uri_t &route : coreRoutes)
            ESP_RETURN_ON_ERROR(httpd_register_uri_handler(newServer, &route), TAG, "%s", route.uri);
        for (const httpd_uri_t &route : activeConfig.appRoutes)
            ESP_RETURN_ON_ERROR(httpd_register_uri_handler(newServer, &route), TAG, "%s", route.uri);
        serverHandle = newServer;
        return ESP_OK;
    }

    // ---- Live data ----

    bool FactoryServer::hasClients() const
    {
        if (serverHandle == nullptr)
            return false;
        size_t clientCount = MAX_CLIENTS;
        int clientSockets[MAX_CLIENTS] = {};
        return httpd_get_client_list(serverHandle, &clientCount, clientSockets) == ESP_OK && clientCount > 0;
    }

    esp_err_t FactoryServer::broadcastText(const char *text)
    {
        if (serverHandle == nullptr || text == nullptr)
            return ESP_ERR_INVALID_STATE;
        size_t clientCount = MAX_CLIENTS;
        int clientSockets[MAX_CLIENTS] = {};
        if (httpd_get_client_list(serverHandle, &clientCount, clientSockets) != ESP_OK)
            return ESP_OK;

        httpd_ws_frame_t textFrame = {};
        textFrame.final = true;
        textFrame.type = HTTPD_WS_TYPE_TEXT;
        textFrame.payload = reinterpret_cast<uint8_t *>(const_cast<char *>(text));
        textFrame.len = strlen(text);
        xSemaphoreTake(sendMutex, portMAX_DELAY);
        for (size_t clientIndex = 0; clientIndex < clientCount; clientIndex++)
            if (httpd_ws_get_fd_info(serverHandle, clientSockets[clientIndex]) == HTTPD_WS_CLIENT_WEBSOCKET)
                httpd_ws_send_frame_async(serverHandle, clientSockets[clientIndex], &textFrame);
        xSemaphoreGive(sendMutex);
        return ESP_OK;
    }

    void FactoryServer::broadcastUploadProgress(const char *phase, size_t writtenBytes, size_t totalBytes, const char *message)
    {
        JsonText<256> progressJson;
        progressJson.append("{\"type\":\"ota_progress\",\"phase\":\"%s\",\"written\":%u,\"total\":%u,\"message\":\"%s\"}",
                            phase, static_cast<unsigned>(writtenBytes), static_cast<unsigned>(totalBytes), message);
        if (progressJson.isComplete())
            broadcastText(progressJson.text());
    }

    // ---- Restart ----

    void FactoryServer::restart(uint32_t delayMs)
    {
        if (activeConfig.beforeRestart != nullptr)
            activeConfig.beforeRestart(activeConfig.callbackContext);
        vTaskDelay(pdMS_TO_TICKS(delayMs));
        esp_restart();
    }
}
