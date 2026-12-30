#include <cstring>
#include <iterator>

#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "json_text.hpp"
#include "nvs_settings.hpp"
#include "routes.hpp"

namespace vx::factory::routes
{
    static const char *TAG = "partition_routes";

    static constexpr uint32_t REBOOT_DELAY_MS = 200;
    static constexpr uint32_t SET_BOOT_DELAY_MS = 500;
    static constexpr const char *FACTORY_LABEL = "factory";
    static constexpr const char *OTA_LABELS[] = {"ota_0", "ota_1"};

    /** @brief Names the state of an OTA slot. @param[in] slotPartition OTA partition @return Text for the web page */
    static const char *slotStateText(const esp_partition_t *slotPartition)
    {
        esp_ota_img_states_t slotState;
        if (esp_ota_get_state_partition(slotPartition, &slotState) != ESP_OK)
            return "UNKNOWN";
        switch (slotState)
        {
        case ESP_OTA_IMG_ABORTED:
            return "ABORTED";
        case ESP_OTA_IMG_INVALID:
            return "INVALID";
        case ESP_OTA_IMG_NEW:
            return "NEW";
        case ESP_OTA_IMG_PENDING_VERIFY:
            return "PENDING";
        case ESP_OTA_IMG_UNDEFINED:
            return "UNDEFINED";
        case ESP_OTA_IMG_VALID:
            return "VALID";
        default:
            return "NO STATE";
        }
    }

    /**
     * @brief Sends a JSON reply.
     * @param[in] request Request in progress
     * @param[in] replyJson Text to send
     * @return ESP_OK, or ESP_FAIL after an error 500 when the text is incomplete
     */
    template <std::size_t CAPACITY_BYTES>
    static esp_err_t sendJson(httpd_req_t *request, const JsonText<CAPACITY_BYTES> &replyJson)
    {
        if (!replyJson.isComplete())
        {
            httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR, "Reply too long");
            return ESP_FAIL;
        }
        httpd_resp_set_type(request, "application/json");
        return httpd_resp_sendstr(request, replyJson.text());
    }

    esp_err_t getVersion(httpd_req_t *request)
    {
        const esp_app_desc_t *appDescription = esp_app_get_description();
        JsonText<256> versionJson;
        versionJson.append("{\"project_name\":\"%s\",\"version\":\"%s\",\"date\":\"%s-%s\",\"hw_rev\":\"%s\"}",
                           appDescription->project_name, appDescription->version, appDescription->date,
                           appDescription->time, serverOf(request).config().hardwareRevision);
        return sendJson(request, versionJson);
    }

    esp_err_t getPartitions(httpd_req_t *request)
    {
        const char *const appLabels[] = {FACTORY_LABEL, OTA_LABELS[0], OTA_LABELS[1]};
        JsonText<1024> partitionsJson;
        partitionsJson.append("{");
        const char *separator = "";
        for (const char *appLabel : appLabels)
        {
            const esp_partition_t *appPartition = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_ANY, appLabel);
            if (appPartition == nullptr)
                continue;
            partitionsJson.append("%s\"%s\":{\"address\":\"0x%08x\",\"size\":%u,\"type\":%d,\"subtype\":%d", separator, appLabel,
                                  static_cast<unsigned>(appPartition->address), static_cast<unsigned>(appPartition->size),
                                  appPartition->type, appPartition->subtype);
            separator = ",";

            esp_app_desc_t appDescription;
            if (esp_ota_get_partition_description(appPartition, &appDescription) == ESP_OK)
                partitionsJson.append(",\"project_name\":\"%s\",\"version\":\"%s\",\"date\":\"%s-%s\"", appDescription.project_name,
                                      appDescription.version, appDescription.date, appDescription.time);
            if (appPartition->subtype != ESP_PARTITION_SUBTYPE_APP_FACTORY)
                partitionsJson.append(",\"state\":\"%s\"", slotStateText(appPartition));
            partitionsJson.append("}");
        }
        partitionsJson.append("}");
        return sendJson(request, partitionsJson);
    }

    esp_err_t getPreviousBoot(httpd_req_t *request)
    {
        int8_t previousSlot = -1; // Factory, unless a main app recorded its slot
        const esp_err_t readResult = vx::nvs::readBootSlot(previousSlot);
        if (readResult != ESP_OK)
            ESP_LOGW(TAG, "Error reading the boot slot: %s", esp_err_to_name(readResult));

        const char *previousLabel = previousSlot == 0 ? OTA_LABELS[0] : previousSlot == 1 ? OTA_LABELS[1] : FACTORY_LABEL;
        const char *updateLabel = previousSlot == 0 ? OTA_LABELS[1] : OTA_LABELS[0];

        // A slot whose image failed is the one to replace
        for (const char *otaLabel : OTA_LABELS)
        {
            const esp_partition_t *otaPartition = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_ANY, otaLabel);
            esp_ota_img_states_t slotState;
            if (otaPartition != nullptr && esp_ota_get_state_partition(otaPartition, &slotState) == ESP_OK &&
                (slotState == ESP_OTA_IMG_ABORTED || slotState == ESP_OTA_IMG_INVALID))
                updateLabel = otaLabel;
        }

        const esp_partition_t *bootPartition = esp_ota_get_boot_partition();
        JsonText<256> bootJson;
        bootJson.append("{\"bootPart\":\"%s\",\"prevRunningPart\":\"%s\",\"recOTAPart\":\"%s\"}",
                        bootPartition != nullptr ? bootPartition->label : FACTORY_LABEL, previousLabel, updateLabel);
        return sendJson(request, bootJson);
    }

    esp_err_t postSetBoot(httpd_req_t *request)
    {
        const char *targetLabel = FACTORY_LABEL;
        for (const char *otaLabel : OTA_LABELS)
            if (strstr(request->uri, otaLabel) != nullptr)
                targetLabel = otaLabel;
        ESP_LOGI(TAG, "Boot target: %s", targetLabel);

        const esp_partition_t *targetPartition = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_ANY, targetLabel);
        if (targetPartition == nullptr)
        {
            httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, "Partition not found");
            return ESP_FAIL;
        }
        const esp_err_t selectResult = esp_ota_set_boot_partition(targetPartition);
        if (selectResult != ESP_OK)
        {
            ESP_LOGE(TAG, "Cannot boot from %s: %s", targetLabel, esp_err_to_name(selectResult));
            httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR, "esp_ota_set_boot_partition failed");
            return ESP_FAIL;
        }
        httpd_resp_sendstr(request, "Boot partition set. Rebooting...");
        serverOf(request).restart(SET_BOOT_DELAY_MS);
    }

    esp_err_t postReboot(httpd_req_t *request)
    {
        httpd_resp_sendstr(request, "Rebooting");
        serverOf(request).restart(REBOOT_DELAY_MS);
    }
}
