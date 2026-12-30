/**
 * @file ext_settings.hpp
 * @brief Loads and saves the input table and the sensor supply switches in NVS.
 *
 * The key names stay here until the interface board adopts the shared components, then they move to
 * common/nvs_keys.hpp. Call nvs_flash_init() before any function here.
 */

#pragma once

#include "esp_err.h"
#include "ext_inputs.hpp"
#include "nvs.h"

namespace vx::ext
{
    namespace keys
    {
        inline constexpr const char *NS = "vx_ext";
        /** u32: one bit per InputId, 1 when the input is read. */
        inline constexpr const char *INPUTS_EN = "inputs_en";
        /** u8: 1 when the 5 V supply of sensor 1 (or 2) is on. */
        inline constexpr const char *SUPPLY_EN[SENSOR_COUNT] = {"supply1_en", "supply2_en"};
    }

    /**
     * @brief Loads the saved settings. Never writes: a missing key gives its blank board default.
     * @param[out] settings Always usable, also when an error is returned
     * @return ESP_OK, also on a blank board, or the first NVS error
     */
    inline esp_err_t loadSettings(ExtSettings &settings)
    {
        settings = ExtSettings{};
        nvs_handle_t h;
        esp_err_t err = nvs_open(keys::NS, NVS_READONLY, &h);
        if (err == ESP_ERR_NVS_NOT_FOUND)
            return ESP_OK; // Nothing was ever saved
        if (err != ESP_OK)
            return err;

        uint32_t inputs = 0;
        err = nvs_get_u32(h, keys::INPUTS_EN, &inputs);
        if (err == ESP_OK)
            settings.inputsEn = inputs & ALL_INPUTS;
        esp_err_t firstError = err == ESP_ERR_NVS_NOT_FOUND ? ESP_OK : err;

        for (int i = 0; i < SENSOR_COUNT; i++)
        {
            uint8_t on = 0;
            err = nvs_get_u8(h, keys::SUPPLY_EN[i], &on);
            if (err == ESP_OK)
                settings.supplyEn[i] = on == 1;
            else if (err != ESP_ERR_NVS_NOT_FOUND && firstError == ESP_OK)
                firstError = err;
        }
        nvs_close(h);
        return firstError;
    }

    /** @brief Saves the settings. Only the factory app calls this. */
    inline esp_err_t saveSettings(const ExtSettings &settings)
    {
        nvs_handle_t h;
        esp_err_t err = nvs_open(keys::NS, NVS_READWRITE, &h);
        if (err != ESP_OK)
            return err;
        err = nvs_set_u32(h, keys::INPUTS_EN, settings.inputsEn & ALL_INPUTS);
        for (int i = 0; i < SENSOR_COUNT && err == ESP_OK; i++)
            err = nvs_set_u8(h, keys::SUPPLY_EN[i], settings.supplyEn[i] ? 1 : 0);
        if (err == ESP_OK)
            err = nvs_commit(h);
        nvs_close(h);
        return err;
    }
}
