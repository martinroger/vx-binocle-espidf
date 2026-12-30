#include "inputs_web.hpp"

#include <cstring>
#include <memory>

#include "cJSON.h"
#include "esp_log.h"
#include "ext_settings.hpp"
#include "live_json.hpp"
#include "sdkconfig.h"

namespace vx::ext_factory
{
    static const char *TAG = "inputs_web";

    static constexpr size_t MAX_BODY_BYTES = 1024;
    static constexpr int PULSE_GPIO[ext::PULSE_COUNT] = {CONFIG_EXT_PULSE0_PIN, CONFIG_EXT_PULSE1_PIN, CONFIG_EXT_PULSE2_PIN};

    /** @brief A parsed JSON text that frees itself. */
    using ParsedJson = std::unique_ptr<cJSON, decltype(&cJSON_Delete)>;

    /** @brief Finds the board of a request. @param[in] request Request in progress @return The board */
    static ext::ExtBoard &boardOf(httpd_req_t *request) { return *static_cast<ext::ExtBoard *>(request->user_ctx); }

    /**
     * @brief Refuses a request.
     * @param[in] request Request in progress
     * @param[in] reason Text for the browser
     * @return ESP_FAIL, which closes the connection
     */
    static esp_err_t refuseRequest(httpd_req_t *request, const char *reason)
    {
        ESP_LOGW(TAG, "%s refused: %s", request->uri, reason);
        httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST, reason);
        return ESP_FAIL;
    }

    /**
     * @brief Receives and parses the body of a request.
     * @param[in] request Request in progress
     * @return The JSON object, or null when the body is missing, too long, cut or not a JSON object
     */
    static ParsedJson receiveJson(httpd_req_t *request)
    {
        char bodyText[MAX_BODY_BYTES + 1] = {};
        size_t receivedBytes = 0;
        if (request->content_len > MAX_BODY_BYTES)
            return {nullptr, &cJSON_Delete};
        while (receivedBytes < request->content_len)
        {
            const int chunkBytes = httpd_req_recv(request, bodyText + receivedBytes, request->content_len - receivedBytes);
            if (chunkBytes <= 0)
                return {nullptr, &cJSON_Delete};
            receivedBytes += static_cast<size_t>(chunkBytes);
        }
        ParsedJson body(cJSON_Parse(bodyText), &cJSON_Delete);
        if (!cJSON_IsObject(body.get()))
            body.reset();
        return body;
    }

    /**
     * @brief Finds an input by its JSON name.
     * @param[in] name Name to look for
     * @param[in] firstInput First input to compare
     * @param[in] inputCount Number of inputs to compare
     * @param[out] foundInput Set when found
     * @return true when the name exists
     */
    static bool findInput(const char *name, ext::InputId firstInput, int inputCount, ext::InputId &foundInput)
    {
        for (int offset = 0; offset < inputCount; offset++)
        {
            const ext::InputId candidate = ext::inputAt(firstInput, offset);
            if (strcmp(name, inputName(candidate)) == 0)
            {
                foundInput = candidate;
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Copies the switches of a request into a table.
     * @param[in] body Body of the request
     * @param[in,out] settings Table to change. Partly changed after an error, so it must then be dropped.
     * @return nullptr on success, otherwise the reason for the browser
     */
    static const char *readSwitches(const cJSON *body, ext::ExtSettings &settings)
    {
        const cJSON *requestedInputs = cJSON_GetObjectItemCaseSensitive(body, "inputs");
        const cJSON *requestedSupplies = cJSON_GetObjectItemCaseSensitive(body, "supplies");
        if ((requestedInputs != nullptr && !cJSON_IsObject(requestedInputs)) ||
            (requestedSupplies != nullptr && !cJSON_IsObject(requestedSupplies)))
            return "inputs and supplies must be objects";

        ext::InputId input = ext::InputId::Count;
        const cJSON *requestedSwitch = nullptr;
        cJSON_ArrayForEach(requestedSwitch, requestedInputs)
        {
            if (!findInput(requestedSwitch->string, ext::InputId::SenderA, INPUT_COUNT, input) || !cJSON_IsBool(requestedSwitch))
                return "Unknown input, or value that is not true or false";
            settings.setEnabled(input, cJSON_IsTrue(requestedSwitch));
        }
        cJSON_ArrayForEach(requestedSwitch, requestedSupplies)
        {
            if (!findInput(requestedSwitch->string, ext::InputId::Sensor1, ext::SENSOR_COUNT, input) || !cJSON_IsBool(requestedSwitch))
                return "Unknown supply, or value that is not true or false";
            settings.supplyEnabled[static_cast<int>(input) - static_cast<int>(ext::InputId::Sensor1)] = cJSON_IsTrue(requestedSwitch);
        }
        return nullptr;
    }

    /** @brief GET /api/inputs. @param[in] request Request in progress @return ESP_OK or a send error */
    static esp_err_t getInputs(httpd_req_t *request)
    {
        const ext::ExtSettings activeSettings = boardOf(request).settings();
        ext::ExtSettings savedSettings;
        const bool isSaved = ext::loadSettings(savedSettings) == ESP_OK && savedSettings == activeSettings;
        InputTableJson tableJson;
        writeInputTableJson(activeSettings, isSaved, PULSE_GPIO, tableJson);
        httpd_resp_set_type(request, "application/json");
        return httpd_resp_sendstr(request, tableJson.text());
    }

    /** @brief POST /api/inputs. @param[in] request Request in progress @return ESP_OK, or ESP_FAIL after an error reply */
    static esp_err_t postInputs(httpd_req_t *request)
    {
        const ParsedJson body = receiveJson(request);
        if (body == nullptr)
            return refuseRequest(request, "Body is not a JSON object of at most 1024 bytes");
        ext::ExtBoard &board = boardOf(request);
        ext::ExtSettings newSettings = board.settings();

        const cJSON *actionItem = cJSON_GetObjectItemCaseSensitive(body.get(), "action");
        if (actionItem == nullptr)
        {
            const char *refusalReason = readSwitches(body.get(), newSettings);
            if (refusalReason != nullptr)
                return refuseRequest(request, refusalReason);
            board.applySettings(newSettings);
            return getInputs(request);
        }

        const char *actionName = cJSON_IsString(actionItem) ? actionItem->valuestring : "";
        esp_err_t nvsResult = ESP_OK;
        if (strcmp(actionName, "save") == 0)
            nvsResult = ext::saveSettings(newSettings);
        else if (strcmp(actionName, "reload") == 0)
            nvsResult = ext::loadSettings(newSettings);
        else
            return refuseRequest(request, "action must be save or reload");
        if (nvsResult != ESP_OK)
        {
            ESP_LOGE(TAG, "%s failed: %s", actionName, esp_err_to_name(nvsResult));
            httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR, esp_err_to_name(nvsResult));
            return ESP_FAIL;
        }
        board.applySettings(newSettings);
        return getInputs(request);
    }

    /**
     * @brief POST /api/sender_range.
     * @param[in] request Request in progress
     * @return ESP_OK, or ESP_FAIL after an error reply
     */
    static esp_err_t postSenderRange(httpd_req_t *request)
    {
        const ParsedJson body = receiveJson(request);
        const cJSON *senderItem = cJSON_GetObjectItemCaseSensitive(body.get(), "sender");
        const cJSON *modeItem = cJSON_GetObjectItemCaseSensitive(body.get(), "mode");
        ext::InputId sender = ext::InputId::Count;
        if (!cJSON_IsString(senderItem) || !cJSON_IsString(modeItem) ||
            !findInput(senderItem->valuestring, ext::InputId::SenderA, ext::SENDER_COUNT, sender))
            return refuseRequest(request, "sender must be sender_a or sender_b, with a mode");
        for (const io::RangeMode mode : {io::RangeMode::Auto, io::RangeMode::Low, io::RangeMode::High})
        {
            if (strcmp(modeItem->valuestring, rangeModeName(mode)) != 0)
                continue;
            boardOf(request).setRangeMode(static_cast<int>(sender) - static_cast<int>(ext::InputId::SenderA), mode);
            httpd_resp_set_type(request, "application/json");
            return httpd_resp_sendstr(request, "{\"status\":\"OK\"}");
        }
        return refuseRequest(request, "mode must be auto, low or high");
    }

    std::array<httpd_uri_t, INPUT_ROUTE_COUNT> makeInputRoutes(ext::ExtBoard &board)
    {
        return {{
            {.uri = "/api/inputs", .method = HTTP_GET, .handler = getInputs, .user_ctx = &board},
            {.uri = "/api/inputs", .method = HTTP_POST, .handler = postInputs, .user_ctx = &board},
            {.uri = "/api/sender_range", .method = HTTP_POST, .handler = postSenderRange, .user_ctx = &board},
        }};
    }
}
