/**
 * @file ext_settings.hpp
 * @brief Loads and saves the input table and the sensor supply switches in NVS.
 *
 * The key names stay here until the interface board adopts the shared components, then they move to
 * common/nvs_keys.hpp. Call nvs_flash_init() before any function here.
 */

#pragma once

#include <string_view>

#include "esp_err.h"
#include "ext_inputs.hpp"
#include "nvs.h"

namespace vx::ext
{
    /** @brief NVS names of the settings. */
    namespace keys
    {
        inline constexpr const char *NS = "vx_ext";
        /** u32: one bit per InputId, 1 when the input is read. */
        inline constexpr const char *INPUTS_EN = "inputs_en";
        /** u8: 1 when the 5 V supply of sensor 1 (or 2) is on. */
        inline constexpr const char *SUPPLY_EN[SENSOR_COUNT] = {"supply1_en", "supply2_en"};

        /**
         * @param[in] name NVS namespace or key
         * @return true when @p name respects the 15 character limit of ESP-IDF
         */
        constexpr bool fits(std::string_view name) { return name.size() <= 15; }
        static_assert(fits(NS) && fits(INPUTS_EN) && fits(SUPPLY_EN[0]) && fits(SUPPLY_EN[1]));
    }

    /**
     * @brief Loads the saved settings. Never writes: a missing key gives its blank board default.
     * @param[out] settings Always usable, also when an error is returned
     * @return ESP_OK, also on a blank board, or the first NVS error
     * @note Thread safety: may be called from any task.
     */
    inline esp_err_t loadSettings(ExtSettings &settings)
    {
        settings = ExtSettings{};
        nvs_handle_t nvsHandle;
        const esp_err_t openResult = nvs_open(keys::NS, NVS_READONLY, &nvsHandle);
        if (openResult == ESP_ERR_NVS_NOT_FOUND)
            return ESP_OK; // Nothing was ever saved
        if (openResult != ESP_OK)
            return openResult;

        uint32_t savedInputsMask = 0;
        const esp_err_t inputsResult = nvs_get_u32(nvsHandle, keys::INPUTS_EN, &savedInputsMask);
        if (inputsResult == ESP_OK)
            settings.enabledInputsMask = savedInputsMask & ALL_INPUTS_MASK;
        esp_err_t firstError = inputsResult == ESP_ERR_NVS_NOT_FOUND ? ESP_OK : inputsResult;

        for (int sensorIndex = 0; sensorIndex < SENSOR_COUNT; sensorIndex++)
        {
            uint8_t savedSupplyEnabled = 0;
            const esp_err_t supplyResult = nvs_get_u8(nvsHandle, keys::SUPPLY_EN[sensorIndex], &savedSupplyEnabled);
            if (supplyResult == ESP_OK)
                settings.supplyEnabled[sensorIndex] = savedSupplyEnabled == 1;
            else if (supplyResult != ESP_ERR_NVS_NOT_FOUND && firstError == ESP_OK)
                firstError = supplyResult;
        }
        nvs_close(nvsHandle);
        return firstError;
    }

    /**
     * @brief Saves the settings. Only the factory app calls this.
     * @param[in] settings Settings to save. Bits of inputs that do not exist are dropped.
     * @return ESP_OK or the first NVS error
     * @note Thread safety: may be called from any task.
     * @note Side effects: writes to flash, which can stall code that does not run from RAM.
     */
    inline esp_err_t saveSettings(const ExtSettings &settings)
    {
        nvs_handle_t nvsHandle;
        esp_err_t result = nvs_open(keys::NS, NVS_READWRITE, &nvsHandle);
        if (result != ESP_OK)
            return result;
        result = nvs_set_u32(nvsHandle, keys::INPUTS_EN, settings.enabledInputsMask & ALL_INPUTS_MASK);
        for (int sensorIndex = 0; sensorIndex < SENSOR_COUNT && result == ESP_OK; sensorIndex++)
            result = nvs_set_u8(nvsHandle, keys::SUPPLY_EN[sensorIndex], settings.supplyEnabled[sensorIndex] ? 1 : 0);
        if (result == ESP_OK)
            result = nvs_commit(nvsHandle);
        nvs_close(nvsHandle);
        return result;
    }
}
