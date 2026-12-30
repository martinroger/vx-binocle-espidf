#include <cinttypes>
#include <cstring>
#include <memory>

#include "esp_log.h"
#include "esp_partition.h"
#include "json_text.hpp"
#include "nvs.h"
#include "nvs_flash.h"
#include "routes.hpp"

namespace vx::factory::routes
{
    static const char *TAG = "nvs_routes";

    /** @brief One NVS entry as JSON. Longer strings are shown as unreadable. */
    using EntryJson = JsonText<512>;

    /**
     * @brief Adds the value of a number entry.
     * @tparam StoredType Integer type in NVS
     * @tparam PrintedType Type that matches @p format
     * @param[in] nvsHandle Open handle on the namespace of the entry
     * @param[in] key Key of the entry
     * @param[in] readNumber The nvs_get_* function of the type
     * @param[in] format printf format of one number, in quotes
     * @param[in,out] entryJson Text to extend
     */
    template <typename StoredType, typename PrintedType>
    static void appendNumber(nvs_handle_t nvsHandle, const char *key, esp_err_t (*readNumber)(nvs_handle_t, const char *, StoredType *),
                             const char *format, EntryJson &entryJson)
    {
        StoredType storedNumber = 0;
        char numberText[32] = "\"<read_err>\"";
        if (readNumber(nvsHandle, key, &storedNumber) == ESP_OK)
            snprintf(numberText, sizeof(numberText), format, static_cast<PrintedType>(storedNumber));
        entryJson.append("%s", numberText);
    }

    /**
     * @brief Adds the value of a text entry.
     * @param[in] nvsHandle Open handle on the namespace of the entry
     * @param[in] key Key of the entry
     * @param[in,out] entryJson Text to extend
     */
    static void appendString(nvs_handle_t nvsHandle, const char *key, EntryJson &entryJson)
    {
        char storedText[128] = {};
        size_t storedBytes = sizeof(storedText);
        if (nvs_get_str(nvsHandle, key, storedText, &storedBytes) == ESP_OK)
            entryJson.append("\"%s\"", storedText);
        else
            entryJson.append("\"<read_err>\"");
    }

    /**
     * @brief Adds the value of an entry, or a text in angle brackets when it cannot be read.
     * @param[in] partitionLabel NVS partition
     * @param[in] entryInfo Namespace, key and type of the entry
     * @param[in,out] entryJson Text to extend
     */
    static void appendValue(const char *partitionLabel, const nvs_entry_info_t &entryInfo, EntryJson &entryJson)
    {
        nvs_handle_t nvsHandle;
        const esp_err_t openResult = nvs_open_from_partition(partitionLabel, entryInfo.namespace_name, NVS_READONLY, &nvsHandle);
        if (openResult != ESP_OK)
        {
            entryJson.append("\"<err: %s>\"", esp_err_to_name(openResult));
            return;
        }
        size_t blobBytes = 0;
        switch (entryInfo.type)
        {
        case NVS_TYPE_U8:
            appendNumber<uint8_t, unsigned>(nvsHandle, entryInfo.key, nvs_get_u8, "\"%u\"", entryJson);
            break;
        case NVS_TYPE_I8:
            appendNumber<int8_t, int>(nvsHandle, entryInfo.key, nvs_get_i8, "\"%d\"", entryJson);
            break;
        case NVS_TYPE_U16:
            appendNumber<uint16_t, unsigned>(nvsHandle, entryInfo.key, nvs_get_u16, "\"%u\"", entryJson);
            break;
        case NVS_TYPE_I16:
            appendNumber<int16_t, int>(nvsHandle, entryInfo.key, nvs_get_i16, "\"%d\"", entryJson);
            break;
        case NVS_TYPE_U32:
            appendNumber<uint32_t, unsigned long>(nvsHandle, entryInfo.key, nvs_get_u32, "\"%lu\"", entryJson);
            break;
        case NVS_TYPE_I32:
            appendNumber<int32_t, long>(nvsHandle, entryInfo.key, nvs_get_i32, "\"%ld\"", entryJson);
            break;
        case NVS_TYPE_U64:
            appendNumber<uint64_t, unsigned long long>(nvsHandle, entryInfo.key, nvs_get_u64, "\"%llu\"", entryJson);
            break;
        case NVS_TYPE_I64:
            appendNumber<int64_t, long long>(nvsHandle, entryInfo.key, nvs_get_i64, "\"%lld\"", entryJson);
            break;
        case NVS_TYPE_STR:
            appendString(nvsHandle, entryInfo.key, entryJson);
            break;
        case NVS_TYPE_BLOB:
            if (nvs_get_blob(nvsHandle, entryInfo.key, nullptr, &blobBytes) == ESP_OK)
                entryJson.append("\"<blob: %u bytes>\"", static_cast<unsigned>(blobBytes));
            else
                entryJson.append("\"<blob: ? bytes>\"");
            break;
        default:
            entryJson.append("\"<unknown_type>\"");
            break;
        }
        nvs_close(nvsHandle);
    }

    /** @brief Names an NVS type. @param[in] entryType Type of the entry @return Text for the web page */
    static const char *typeText(nvs_type_t entryType)
    {
        switch (entryType)
        {
        case NVS_TYPE_U8:
            return "uint8";
        case NVS_TYPE_I8:
            return "int8";
        case NVS_TYPE_U16:
            return "uint16";
        case NVS_TYPE_I16:
            return "int16";
        case NVS_TYPE_U32:
            return "uint32";
        case NVS_TYPE_I32:
            return "int32";
        case NVS_TYPE_U64:
            return "uint64";
        case NVS_TYPE_I64:
            return "int64";
        case NVS_TYPE_STR:
            return "string";
        case NVS_TYPE_BLOB:
            return "blob";
        default:
            return "any/unknown";
        }
    }

    /**
     * @brief Calls a function for each NVS partition of the table.
     * @param[in] visitPartition Called with each partition
     */
    template <typename Visitor>
    static void forEachNvsPartition(Visitor visitPartition)
    {
        esp_partition_iterator_t partitionIterator = esp_partition_find(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_NVS, nullptr);
        while (partitionIterator != nullptr)
        {
            visitPartition(*esp_partition_get(partitionIterator));
            partitionIterator = esp_partition_next(partitionIterator); // Also frees it after the last one
        }
    }

    esp_err_t getNvsList(httpd_req_t *request)
    {
        httpd_resp_set_type(request, "application/json");
        httpd_resp_sendstr_chunk(request, "[");
        const char *separator = "";
        forEachNvsPartition([&](const esp_partition_t &nvsPartition) {
            nvs_iterator_t entryIterator = nullptr;
            esp_err_t findResult = nvs_entry_find(nvsPartition.label, nullptr, NVS_TYPE_ANY, &entryIterator);
            while (findResult == ESP_OK)
            {
                nvs_entry_info_t entryInfo;
                nvs_entry_info(entryIterator, &entryInfo);
                EntryJson entryJson;
                entryJson.append("%s{\"partition\":\"%s\",\"namespace\":\"%s\",\"key\":\"%s\",\"type\":\"%s\",\"value\":", separator,
                                 nvsPartition.label, entryInfo.namespace_name, entryInfo.key, typeText(entryInfo.type));
                appendValue(nvsPartition.label, entryInfo, entryJson);
                entryJson.append("}");
                httpd_resp_sendstr_chunk(request, entryJson.text());
                separator = ",";
                findResult = nvs_entry_next(&entryIterator);
            }
            nvs_release_iterator(entryIterator);
        });
        httpd_resp_sendstr_chunk(request, "]");
        return httpd_resp_sendstr_chunk(request, nullptr);
    }

    esp_err_t postNvsWipe(httpd_req_t *request)
    {
        ESP_LOGW(TAG, "Erasing all NVS partitions");
        bool isEverythingErased = true;
        forEachNvsPartition([&](const esp_partition_t &nvsPartition) {
            nvs_flash_deinit_partition(nvsPartition.label);
            const esp_err_t eraseResult = nvs_flash_erase_partition(nvsPartition.label);
            const esp_err_t initResult = nvs_flash_init_partition(nvsPartition.label);
            if (eraseResult != ESP_OK || initResult != ESP_OK)
            {
                ESP_LOGE(TAG, "NVS partition %s: erase %s, start %s", nvsPartition.label, esp_err_to_name(eraseResult),
                         esp_err_to_name(initResult));
                isEverythingErased = false;
            }
        });

        const FactoryConfig &factoryConfig = serverOf(request).config();
        if (factoryConfig.afterNvsErase != nullptr)
            factoryConfig.afterNvsErase(factoryConfig.callbackContext);
        if (!isEverythingErased)
        {
            httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR, "An NVS partition could not be erased");
            return ESP_FAIL;
        }
        httpd_resp_set_type(request, "application/json");
        return httpd_resp_sendstr(request, "{\"status\":\"OK\",\"message\":\"All NVS partitions erased and reinitialized successfully.\"}");
    }
}
