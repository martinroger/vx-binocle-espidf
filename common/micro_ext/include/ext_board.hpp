/**
 * @file ext_board.hpp
 * @brief The micro ext board: safe start, supplies, input table and the three acquisition tasks.
 *
 * Call order at boot: holdSafeState(), powerUp(), startAcquisition(), waitFirstSnapshot(). A missing chip never
 * stops this sequence. It shows in the snapshot, and the tasks keep trying to reach it.
 */

#pragma once

#include "ads1115_adc.hpp"
#include "esp_err.h"
#include "ext_inputs.hpp"
#include "ext_scan.hpp"
#include "ext_snapshot.hpp"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "input_expander.hpp"
#include "pulse_capture.hpp"
#include "resistive_sender.hpp"

namespace vx::ext
{
    class ExtBoard
    {
    public:
        ExtBoard();
        ExtBoard(const ExtBoard &) = delete;
        ExtBoard &operator=(const ExtBoard &) = delete;

        /** CAN TX recessive, both sensor supplies off, main 5 V off, both senders on the low range. */
        esp_err_t holdSafeState();

        /** Main 5 V on, then the sensor supplies that @p settings enables. */
        esp_err_t powerUp(const ExtSettings &settings);

        /** Prepares I2C, ADCs, expander and capture, then starts the tasks. Call once, after powerUp(). */
        esp_err_t startAcquisition();

        /** @return true once every group of the snapshot was filled at least once. */
        bool waitFirstSnapshot(uint32_t timeoutMs) const;

        SensorSnapshot snapshot() const;

        /** Applies new settings at once, in RAM only. ext_settings.hpp saves them. */
        void applySettings(const ExtSettings &settings);
        ExtSettings settings() const;

        /** @param sender 0 for A, 1 for B. Not saved: Auto after a restart. */
        void setRangeMode(int sender, io::RangeMode mode);

        /** Sensor supplies off, then main 5 V off. Call before a restart. */
        void powerDown();

    private:
        static void analogTask(void *self);
        static void digitalTask(void *self);
        static void pulseTask(void *self);

        void scanAnalog();
        void readDigital();
        void readPulses();
        void convert(const ScanPlan &plan, AdcSample (&u11)[4], AdcSample (&senderRef)[SENDER_COUNT], AdcSample (&u12)[4]);
        io::SenderReading updateSender(int index, bool enabled, io::RangeMode mode, AdcSample &sample, AdcSample &ref);
        void switchRange(int index, io::SenderRange range);
        void driveSupplies(const ExtSettings &s);

        Ads1115Adc u11;
        Ads1115Adc u12;
        io::InputExpander expander;
        io::PulseCaptureTimer captureTimer;
        io::PulseCapture capture[PULSE_COUNT];
        bool captureReady = false; // Written once, before the tasks start
        io::ResistiveSender sender[SENDER_COUNT]; // Only touched by the analog task

        SemaphoreHandle_t mutex;        // Guards everything below
        SensorSnapshot latest;
        ExtSettings active;
        io::RangeMode rangeMode[SENDER_COUNT] = {io::RangeMode::Auto, io::RangeMode::Auto};
        bool isPowered = false;

        EventGroupHandle_t filled;
        TaskHandle_t digitalTaskHandle = nullptr;
    };
}
