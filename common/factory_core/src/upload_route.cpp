#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <memory>

#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "json_text.hpp"
#include "routes.hpp"

namespace vx::factory::routes
{
    static const char *TAG = "upload_route";

    static constexpr size_t RECEIVE_BUFFER_BYTES = 4096;
    static constexpr size_t MIN_IMAGE_BYTES = 4096;
    static constexpr size_t PROGRESS_STEP_BYTES = 32768;
    static constexpr const char *UPLOAD_PHASE = "local_ota";

    /** @brief Why an upload failed. */
    struct UploadFailure
    {
        const char *reason = nullptr; ///< Text for the log and for the browser, nullptr = no failure
        httpd_err_code_t errorCode = HTTPD_500_INTERNAL_SERVER_ERROR;
    };

    /** @brief Reads and drops the rest of the body, so that the browser gets the reply. @param[in] request Request */
    static void drainBody(httpd_req_t *request)
    {
        static char droppedBytes[1024]; // Only the web server task gets here
        size_t remainingBytes = request->content_len;
        while (remainingBytes > 0)
        {
            const int receivedBytes = httpd_req_recv(request, droppedBytes, std::min(remainingBytes, sizeof(droppedBytes)));
            if (receivedBytes <= 0)
                return;
            remainingBytes -= static_cast<size_t>(receivedBytes);
        }
    }

    /**
     * @brief Refuses an upload.
     * @param[in] request Request in progress
     * @param[in] errorCode HTTP error
     * @param[in] reason Text for the log and for the browser
     * @return ESP_FAIL, which closes the connection
     */
    static esp_err_t refuseUpload(httpd_req_t *request, httpd_err_code_t errorCode, const char *reason)
    {
        ESP_LOGE(TAG, "%s", reason);
        drainBody(request);
        httpd_resp_send_err(request, errorCode, reason);
        return ESP_FAIL;
    }

    /**
     * @brief Finds the description of the app in the first bytes of an image.
     * @param[in] imageStart First bytes of the image, aligned on 4 bytes
     * @param[in] availableBytes Number of bytes received so far
     * @param[out] appDescription Filled when found
     * @return true when the image holds a description
     */
    static bool findAppDescription(const char *imageStart, size_t availableBytes, esp_app_desc_t &appDescription)
    {
        for (size_t offset = 0; offset + sizeof(esp_app_desc_t) <= availableBytes; offset += sizeof(uint32_t))
        {
            uint32_t magicWord = 0;
            memcpy(&magicWord, imageStart + offset, sizeof(magicWord));
            if (magicWord == ESP_APP_DESC_MAGIC_WORD)
            {
                memcpy(&appDescription, imageStart + offset, sizeof(appDescription));
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Receives an exact number of bytes. Waits as long as the browser stays connected.
     * @param[in] request Request in progress
     * @param[out] chunkBuffer Filled with the bytes
     * @param[in] chunkBytes Number of bytes to receive, at most what is left of the body
     * @return false when the connection was lost
     */
    static bool receiveChunk(httpd_req_t *request, char *chunkBuffer, size_t chunkBytes)
    {
        size_t filledBytes = 0;
        while (filledBytes < chunkBytes)
        {
            const int receivedBytes = httpd_req_recv(request, chunkBuffer + filledBytes, chunkBytes - filledBytes);
            if (receivedBytes == HTTPD_SOCK_ERR_TIMEOUT)
                continue;
            if (receivedBytes <= 0)
                return false;
            filledBytes += static_cast<size_t>(receivedBytes);
        }
        return true;
    }

    /**
     * @brief Copies the body of the request to an OTA partition, and tells the browsers the progress.
     * @param[in] request Request in progress
     * @param[in] updatePartition Partition to write
     * @param[out] appDescription Description of the new app
     * @param[out] otaHandle Update in progress, to end with esp_ota_end()
     * @return The failure, without a reason on success. After a failure the update is already cancelled.
     */
    static UploadFailure writeImage(httpd_req_t *request, const esp_partition_t *updatePartition, esp_app_desc_t &appDescription,
                                    esp_ota_handle_t &otaHandle)
    {
        const std::unique_ptr<char, decltype(&free)> receiveBuffer(static_cast<char *>(malloc(RECEIVE_BUFFER_BYTES)), &free);
        if (receiveBuffer == nullptr)
            return {"Could not allocate reception buffer"};

        const size_t imageBytes = request->content_len;
        size_t writtenBytes = 0;
        size_t lastProgressBytes = 0;
        while (writtenBytes < imageBytes)
        {
            const size_t chunkBytes = std::min(imageBytes - writtenBytes, RECEIVE_BUFFER_BYTES);
            const bool isFirstChunk = writtenBytes == 0;
            if (!receiveChunk(request, receiveBuffer.get(), chunkBytes))
            {
                if (!isFirstChunk)
                    esp_ota_abort(otaHandle);
                return {"Chunk retrieval failed."};
            }
            if (isFirstChunk)
            {
                if (!findAppDescription(receiveBuffer.get(), chunkBytes, appDescription))
                    return {"No valid image header in file", HTTPD_400_BAD_REQUEST};
                if (esp_ota_begin(updatePartition, imageBytes, &otaHandle) != ESP_OK)
                    return {"Could not start OTA!"};
            }
            if (esp_ota_write(otaHandle, receiveBuffer.get(), chunkBytes) != ESP_OK)
            {
                esp_ota_abort(otaHandle);
                return {"Could not write OTA segment."};
            }
            writtenBytes += chunkBytes;

            if (writtenBytes - lastProgressBytes >= PROGRESS_STEP_BYTES || writtenBytes == imageBytes)
            {
                serverOf(request).broadcastUploadProgress(UPLOAD_PHASE, writtenBytes, imageBytes, "Flashing local OTA partition...");
                lastProgressBytes = writtenBytes;
                vTaskDelay(pdMS_TO_TICKS(1)); // Lets the network send the progress
            }
        }
        return {};
    }

    esp_err_t postUpload(httpd_req_t *request)
    {
        char queryText[64] = {};
        char sizeText[12] = {};
        char targetLabel[8] = {};
        if (httpd_req_get_url_query_str(request, queryText, sizeof(queryText)) != ESP_OK ||
            httpd_query_key_value(queryText, "size", sizeText, sizeof(sizeText)) != ESP_OK ||
            httpd_query_key_value(queryText, "target", targetLabel, sizeof(targetLabel)) != ESP_OK)
            return refuseUpload(request, HTTPD_400_BAD_REQUEST, "Query must hold target and size");
        if (strcmp(targetLabel, "ota_0") != 0 && strcmp(targetLabel, "ota_1") != 0)
            return refuseUpload(request, HTTPD_400_BAD_REQUEST, "Target partition unknown");
        const esp_partition_t *updatePartition = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_ANY, targetLabel);
        if (updatePartition == nullptr)
            return refuseUpload(request, HTTPD_500_INTERNAL_SERVER_ERROR, "Could not find target partition");
        if (strtoul(sizeText, nullptr, 10) != request->content_len)
            return refuseUpload(request, HTTPD_400_BAD_REQUEST, "File size does not match content length");
        if (request->content_len < MIN_IMAGE_BYTES)
            return refuseUpload(request, HTTPD_400_BAD_REQUEST, "File size is suspiciously too small");

        ESP_LOGI(TAG, "Writing %u bytes to %s", static_cast<unsigned>(request->content_len), targetLabel);
        esp_app_desc_t appDescription = {};
        esp_ota_handle_t otaHandle = 0;
        const UploadFailure uploadFailure = writeImage(request, updatePartition, appDescription, otaHandle);
        if (uploadFailure.reason != nullptr)
            return refuseUpload(request, uploadFailure.errorCode, uploadFailure.reason);

        FactoryServer &server = serverOf(request);
        server.broadcastUploadProgress(UPLOAD_PHASE, request->content_len, request->content_len, "Verifying binary and SHA256...");
        if (esp_ota_end(otaHandle) != ESP_OK)
        {
            if (esp_partition_erase_range(updatePartition, 0, updatePartition->size) != ESP_OK)
                ESP_LOGE(TAG, "Could not erase partition %s", updatePartition->label);
            ESP_LOGE(TAG, "The written image is not valid");
            httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR, "OTA validation failed");
            return ESP_FAIL;
        }
        if (esp_ota_set_boot_partition(updatePartition) != ESP_OK)
            ESP_LOGW(TAG, "Could not select %s for the next boot", updatePartition->label);

        JsonText<256> resultJson;
        resultJson.append("{\"status\":\"OK\",\"project_name\":\"%s\",\"version\":\"%s\",\"date_time\":\"%s-%s\"}",
                          appDescription.project_name, appDescription.version, appDescription.date, appDescription.time);
        httpd_resp_set_type(request, "application/json");
        return httpd_resp_sendstr(request, resultJson.text());
    }
}
