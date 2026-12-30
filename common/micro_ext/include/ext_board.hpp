/**
 * @file ext_board.hpp
 * @brief The micro ext board: safe start, supplies, input table and the three acquisition tasks.
 *
 * Call order at boot: holdSafeState(), powerUp(), startAcquisition(), waitFirstSnapshot(). A missing chip never
 * stops this sequence, it shows in the snapshot. An ADC that is missing at boot is not read until the next restart.
 */

#pragma once

#include "ads1115_adc.hpp"
#include "esp_err.h"
#include "ext_inputs.hpp"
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
    /**
     * @brief The whole board behind one object. An app creates one, for its whole life.
     *
     * @note Thread safety: snapshot(), settings(), applySettings(), setRangeMode(), rangeMode(), waitFirstSnapshot()
     *       and powerDown() may be called from any task. The start-up calls belong to one task. Nothing here may be called
     *       from an interrupt.
     */
    class ExtBoard
    {
    public:
        ExtBoard();
        ExtBoard(const ExtBoard &) = delete;
        ExtBoard &operator=(const ExtBoard &) = delete;

        /**
         * @brief Puts every output in its safe state. The first call of an app.
         *
         * CAN TX is held recessive, both sensor supplies and the main 5 V are off, both senders are on the low range.
         *
         * @return ESP_OK or a GPIO driver error
         */
        esp_err_t holdSafeState();

        /**
         * @brief Switches the main 5 V on, then the sensor supplies that @p newSettings enables.
         * @param[in] newSettings Settings to start with, usually from loadSettings()
         * @return ESP_OK or a GPIO driver error
         * @note Side effects: blocks the calling task for 20 ms while the main 5 V settles.
         */
        esp_err_t powerUp(const ExtSettings &newSettings);

        /**
         * @brief Prepares I2C, ADCs, expander and pulse capture, then starts the tasks. Call once, after powerUp().
         * @return ESP_OK, also when a chip is missing. An error when I2C or a task could not start.
         * @note Side effects: creates three tasks, takes the I2C controller 0, the capture timer of MCPWM group 0, three
         *       of the four general purpose timers and the GPIO interrupt service.
         */
        esp_err_t startAcquisition();

        /**
         * @brief Waits until every group of the snapshot was filled at least once.
         * @param[in] timeoutMs Longest wait, in milliseconds
         * @return true when all groups are filled, false after the timeout
         */
        bool waitFirstSnapshot(uint32_t timeoutMs) const;

        /** @return A copy of the latest readings and of the settings in force */
        SensorSnapshot snapshot() const;

        /**
         * @brief Applies new settings at once, in RAM only. saveSettings() stores them.
         * @param[in] newSettings Settings to apply. Bits of inputs that do not exist are dropped.
         * @note Side effects: switches the sensor supplies. The readings follow within one period of their task.
         */
        void applySettings(const ExtSettings &newSettings);

        /** @return A copy of the settings in force */
        ExtSettings settings() const;

        /**
         * @brief Chooses or releases the range of a sender. Not saved: Auto after a restart.
         * @param[in] senderIndex 0 for A, 1 for B. Any other value is ignored.
         * @param[in] mode Auto, or the range to hold
         */
        void setRangeMode(int senderIndex, io::RangeMode mode);

        /** @param[in] senderIndex 0 for A, 1 for B @return Who chooses the range of the sender. Auto for any other index. */
        io::RangeMode rangeMode(int senderIndex) const;

        /** @brief Switches the sensor supplies off, then the main 5 V. Call before a restart. */
        void powerDown();

    private:
        /** @brief Task: scans the ADCs, then pauses 200 ms. @param[in] context The ExtBoard object */
        static void analogTask(void *context);
        /** @brief Task: reads the expander on its interrupt and every 200 ms. @param[in] context The ExtBoard object */
        static void digitalTask(void *context);
        /** @brief Task: reads the pulse inputs every 25 ms. @param[in] context The ExtBoard object */
        static void pulseTask(void *context);

        /** @brief Converts the enabled channels, updates both senders and publishes the analog group. */
        void scanAnalogInputs();
        /** @brief Reads the expander and publishes the digital group. */
        void readDigitalInputs();
        /** @brief Starts or stops the pulse inputs as the settings ask, and publishes the pulse group. */
        void readPulseInputs();

        /**
         * @brief Computes the resistance of a sender and, when the range must change, switches it and reads again.
         * @param[in] senderIndex 0 for A, 1 for B
         * @param[in] isMeasured false when the input is disabled or its ADC is missing: the range goes back to low
         * @param[in] mode Auto, or the range to hold
         * @param[in,out] senderRaw ADC counts of the sender, replaced after a range change
         * @param[in] referenceRaw ADC counts of the 3V3 rail
         * @return The reading on the final range
         * @note Side effects: a range change blocks the analog task for about 23 ms.
         */
        io::SenderReading updateSender(int senderIndex, bool isMeasured, io::RangeMode mode, int16_t &senderRaw, int16_t referenceRaw);

        /** @brief Drives the range line. @param[in] senderIndex 0 for A, 1 for B @param[in] newRange Wanted range */
        void switchRange(int senderIndex, io::SenderRange newRange);

        /** @brief Drives both sensor supplies. Call with the state mutex held. @param[in] newSettings Wanted supplies */
        void driveSensorSupplies(const ExtSettings &newSettings);

        Ads1115Adc adcU11;
        Ads1115Adc adcU12;
        io::InputExpander inputExpander;
        io::PulseCaptureTimer pulseCaptureTimer;
        io::PulseCapture pulseCapture[PULSE_COUNT];
        io::ResistiveSender resistiveSender[SENDER_COUNT]; ///< Only touched by the analog task

        bool isU11Ready = false;          ///< Set up at boot. Written once, before the tasks start.
        bool isU12Ready = false;          ///< Same
        bool isPulseCaptureReady = false; ///< Same

        SemaphoreHandle_t stateMutex; ///< Guards the four members below
        SensorSnapshot latestSnapshot;
        ExtSettings activeSettings;
        io::RangeMode senderRangeMode[SENDER_COUNT] = {io::RangeMode::Auto, io::RangeMode::Auto};
        bool isMain5vOn = false;

        EventGroupHandle_t filledGroups; ///< One bit per group of the snapshot that was filled
        TaskHandle_t digitalTaskHandle = nullptr;
    };
}
