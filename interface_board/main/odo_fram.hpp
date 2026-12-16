/**
 * @file odo_fram.hpp
 * @brief Odometer and trip persistence in the FRAM (v0.4 interface board), with NVS as the backup.
 *
 * With a working FRAM:
 * - the odometer, trip and pending speed pulses are written to the FRAM every odometer cycle (250 ms) when they change;
 * - NVS (nvs_odo) is written once per km, and on trip reset.
 * Without a FRAM (v0.3 and older images, or a v0.4 board whose FRAM is missing or failing), the odometer task keeps
 * the NVS write every 100 m.
 *
 * A missing or failing FRAM puts the board in degraded mode but never triggers a rollback.
 */

#pragma once

#include "hw_revision.hpp"

#if CONFIG_HW_HAS_FRAM

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "binocan.h"
#include "fram_fm24cl16b.hpp"
#include "global_vars.hpp"

namespace odo_fram
{
    inline constexpr const char *LOG_TAG = "ODO_FRAM";
    inline vx::fram::Fm24cl16b chip;
    inline vx::fram::Fm24OdoSlots slots{chip};
    inline SemaphoreHandle_t lock = nullptr;
    /** FRAM present and holding the current record: NVS drops to the 1 km cadence. */
    inline bool active = false;
    /** FRAM missing or a write failed: reported as degraded on CAN. */
    inline bool fault = false;
    inline vx::fram::OdoRecord lastSaved;
    /** Odometer km last written to NVS. */
    inline uint32_t lastNvsKm = 0;
    /** Set once app_main has validated the image; before that a fault must not touch smState (it would block it). */
    inline bool startupDone = false;

    /** Disable the FRAM path and catch NVS up so the 100 m fallback starts from current values. */
    inline void fallBackToNvs()
    {
        active = false;
        fault = true;
        if (startupDone) // during startup, app_main reports the fault after validating the image
            itfBoard.smState = BINOCAN_ITF_BOARD_ST_ITF_SM_ST_DEGRADED_CHOICE;
        odometer_set(odometer_m);
        trip_set(trip_m);
    }
}

/** @return true while the FRAM holds the odometer (NVS only every km). */
inline bool odoFramActive()
{
    return odo_fram::active;
}

/**
 * Called by app_main once the image is validated (or startup ended degraded).
 * @return true when the FRAM is missing or failed since boot, so the caller reports degraded mode.
 */
inline bool odoFramStartupDone()
{
    odo_fram::startupDone = true;
    return odo_fram::fault;
}

/**
 * Bring up the FRAM after i2cdev_init() and after odometer_m / trip_m were read from NVS. Picks FRAM or NVS
 * (fram_odo_record.hpp, chooseAtBoot), restores the pending pulses and reseeds the FRAM when NVS won.
 * @return ESP_OK when the FRAM is in use, an error otherwise (the caller continues on NVS, degraded, no rollback).
 */
inline esp_err_t odoFramBoot()
{
    using namespace odo_fram;
    lock = xSemaphoreCreateMutex();
    const uint32_t nvsOdometerM = odometer_m;
    lastNvsKm = nvsOdometerM / 1000;

    esp_err_t err = lock ? chip.init((i2c_port_t)0, (gpio_num_t)CONFIG_SDA_PIN, (gpio_num_t)CONFIG_SCL_PIN) : ESP_ERR_NO_MEM;
    if (err == ESP_OK && !chip.isPresent())
        err = ESP_ERR_NOT_FOUND;
    vx::fram::SlotScan scan;
    if (err == ESP_OK)
        err = slots.scan(scan);
    if (err != ESP_OK)
    {
        ESP_LOGE(LOG_TAG, "FRAM not usable (%s), odometer stays on NVS every 100 m", esp_err_to_name(err));
        fault = true;
        return err;
    }

    const int newest = scan.newest();
    const vx::fram::OdoRecord framRec = newest >= 0 ? scan.rec[newest] : vx::fram::OdoRecord{};
    const vx::fram::BootChoice choice = vx::fram::chooseAtBoot(newest >= 0, framRec, odometer_m, trip_m);
    odometer_m = choice.value.odometerM;
    trip_m = choice.value.tripM;
    pwmCapSpeed.pulse_counter += choice.value.pendingPulses;
    ESP_LOGI(LOG_TAG, "FRAM slot A %s, slot B %s. Using %s: odometer %lu m, trip %lu m, pending %lu pulses",
             scan.valid[0] ? "valid" : "empty", scan.valid[1] ? "valid" : "empty", choice.fromFram ? "FRAM" : "NVS",
             (unsigned long)odometer_m, (unsigned long)trip_m, (unsigned long)choice.value.pendingPulses);

    lastSaved = choice.value;
    if (choice.seedFram)
    {
        err = slots.save(lastSaved);
        if (err != ESP_OK)
        {
            ESP_LOGE(LOG_TAG, "Could not seed the FRAM (%s), odometer stays on NVS every 100 m", esp_err_to_name(err));
            fault = true;
            return err;
        }
        ESP_LOGI(LOG_TAG, "FRAM seeded from NVS");
    }
    active = true;
    return ESP_OK;
}

/**
 * Persist the current odometer state: FRAM when it changed, NVS when the odometer entered a new km.
 * Called every odometer cycle and after a trip reset. No-op when the FRAM is not active.
 */
inline void odoFramPersist()
{
    using namespace odo_fram;
    if (!active || xSemaphoreTake(lock, pdMS_TO_TICKS(100)) != pdTRUE)
        return;
    vx::fram::OdoRecord rec;
    rec.odometerM = odometer_m;
    rec.tripM = trip_m;
    rec.pendingPulses = pwmCapSpeed.pulse_counter;
    if (!rec.sameValues(lastSaved))
    {
        esp_err_t err = slots.save(rec);
        if (err == ESP_OK)
            lastSaved = rec;
        else
        {
            ESP_LOGE(LOG_TAG, "FRAM write failed (%s), back to NVS every 100 m", esp_err_to_name(err));
            fallBackToNvs();
        }
    }
    if (active && odometer_m / 1000 != lastNvsKm)
    {
        if (odometer_set(odometer_m) == ESP_OK && trip_set(trip_m) == ESP_OK)
            lastNvsKm = odometer_m / 1000;
        else
            ESP_LOGW(LOG_TAG, "NVS backup write failed, retrying next cycle");
    }
    xSemaphoreGive(lock);
}

#else // no FRAM on this revision: the odometer task keeps the NVS write every 100 m

inline bool odoFramActive() { return false; }
inline bool odoFramStartupDone() { return false; }
inline void odoFramPersist() {}

#endif
