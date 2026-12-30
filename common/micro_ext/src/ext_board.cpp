#include "ext_board.hpp"

#include "coefficients.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "ext_scan.hpp"
#include "i2cdev.h"
#include "sdkconfig.h"

namespace vx::ext
{
    static const char *TAG = "ext_board";

    /** @brief Converts a pin number of the Kconfig menu. @param[in] pinNumber GPIO number @return The driver's type */
    static constexpr gpio_num_t toGpio(int pinNumber) { return static_cast<gpio_num_t>(pinNumber); }

    static constexpr i2c_port_t I2C_PORT = I2C_NUM_0;
    static constexpr int MCPWM_GROUP = 0;
    static constexpr gpio_num_t I2C_SDA_GPIO = toGpio(CONFIG_EXT_I2C_SDA_PIN);
    static constexpr gpio_num_t I2C_SCL_GPIO = toGpio(CONFIG_EXT_I2C_SCL_PIN);
    static constexpr gpio_num_t EXPANDER_INT_GPIO = toGpio(CONFIG_EXT_EXPANDER_INT_PIN);
    static constexpr gpio_num_t CAN_TX_GPIO = toGpio(CONFIG_EXT_CAN_TX_PIN);
    static constexpr gpio_num_t MAIN_5V_GPIO = toGpio(CONFIG_EXT_5V_EN_PIN);
    static constexpr gpio_num_t SENSOR_SUPPLY_GPIO[SENSOR_COUNT] = {toGpio(CONFIG_EXT_SENSOR1_SUPPLY_PIN),
                                                                    toGpio(CONFIG_EXT_SENSOR2_SUPPLY_PIN)};
    static constexpr gpio_num_t SENDER_RANGE_GPIO[SENDER_COUNT] = {toGpio(CONFIG_EXT_SENDER_A_RANGE_PIN),
                                                                   toGpio(CONFIG_EXT_SENDER_B_RANGE_PIN)};
    static constexpr gpio_num_t PULSE_GPIO[PULSE_COUNT] = {toGpio(CONFIG_EXT_PULSE0_PIN), toGpio(CONFIG_EXT_PULSE1_PIN),
                                                           toGpio(CONFIG_EXT_PULSE2_PIN)};

    static constexpr uint8_t U11_ADDRESS = 0x48;
    static constexpr uint8_t U12_ADDRESS = 0x49;
    static constexpr uint8_t EXPANDER_ADDRESS = 0x20;

    // The enable lines drive a transistor that pulls the regulator's enable pin low, so 1 is off
    static constexpr int SENSOR_SUPPLY_ON_LEVEL = 0;
    static constexpr int SENSOR_SUPPLY_OFF_LEVEL = 1;

    static constexpr uint32_t MAIN_5V_SETTLE_MS = 20;
    static constexpr uint32_t RANGE_SETTLE_MS = Ads1115Adc::CONVERSION_MS + 5; // Same as the interface board
    static constexpr uint32_t ANALOG_PAUSE_MS = 200;                           // Between two scans
    static constexpr uint32_t DIGITAL_PERIOD_MS = 200;                         // Also read at once when an input changes
    static constexpr uint32_t PULSE_PERIOD_MS = 25;

    static constexpr UBaseType_t ANALOG_TASK_PRIORITY = 5;
    static constexpr UBaseType_t DIGITAL_TASK_PRIORITY = 4;
    static constexpr UBaseType_t PULSE_TASK_PRIORITY = 4;
    static constexpr uint32_t ANALOG_TASK_STACK_BYTES = 4096;
    static constexpr uint32_t DIGITAL_TASK_STACK_BYTES = 3072;
    static constexpr uint32_t PULSE_TASK_STACK_BYTES = 3072;
    static constexpr BaseType_t TASK_CORE = CONFIG_EXT_ACQ_CORE_AFFINITY < 0 ? tskNO_AFFINITY : CONFIG_EXT_ACQ_CORE_AFFINITY;

    static constexpr EventBits_t ANALOG_FILLED_BIT = 1 << 0;
    static constexpr EventBits_t DIGITAL_FILLED_BIT = 1 << 1;
    static constexpr EventBits_t PULSE_FILLED_BIT = 1 << 2;

    /** @brief Same resistors as the interface board's fuel sender input, so the same factors. */
    static constexpr io::ResistiveSender::Config SENDER_CONFIG = {
        .lowRangeFactorOhm = static_cast<float>(COEFF_K_FACTOR_LOW_SENSE),
        .highRangeFactorOhm = static_cast<float>(COEFF_K_FACTOR_HI_SENSE),
        .correctionMultiplier = static_cast<float>(COEFF_FUEL_CORRECTION_MULT),
        .switchToHighOhm = static_cast<float>(COEFF_FUEL_SWITCH_TO_HI_R),
        .switchToLowOhm = static_cast<float>(COEFF_FUEL_SWITCH_TO_LOW_R),
        .openCircuitOhm = static_cast<float>(COEFF_FUEL_OC_R),
        .referenceMinRaw = static_cast<float>(COEFF_VREF_MIN_V) / ADC_VOLTS_PER_COUNT,
        .referenceMaxRaw = static_cast<float>(COEFF_VREF_MAX_V) / ADC_VOLTS_PER_COUNT,
        .referenceDefaultRaw = static_cast<float>(COEFF_VREF_DEFAULT_V) / ADC_VOLTS_PER_COUNT,
    };

    namespace
    {
        /** @brief Holds a mutex for the life of the object, so that every return path releases it. */
        class MutexGuard
        {
        public:
            /** @brief Takes the mutex, waiting as long as needed. @param[in] mutexToHold Mutex to take */
            explicit MutexGuard(SemaphoreHandle_t mutexToHold) : heldMutex(mutexToHold) { xSemaphoreTake(heldMutex, portMAX_DELAY); }
            ~MutexGuard() { xSemaphoreGive(heldMutex); }
            MutexGuard(const MutexGuard &) = delete;
            MutexGuard &operator=(const MutexGuard &) = delete;

        private:
            SemaphoreHandle_t heldMutex;
        };

        /**
         * @brief Makes a pin an output. The level is set before the direction, so the pin never drives the wrong level.
         * @param[in] outputGpio Pin to configure
         * @param[in] initialLevel Level it starts with, 0 or 1
         * @return ESP_OK or a GPIO driver error
         */
        esp_err_t makeOutput(gpio_num_t outputGpio, int initialLevel)
        {
            ESP_RETURN_ON_ERROR(gpio_reset_pin(outputGpio), TAG, "reset GPIO %d", outputGpio);
            ESP_RETURN_ON_ERROR(gpio_set_level(outputGpio, initialLevel), TAG, "set GPIO %d", outputGpio);
            return gpio_set_direction(outputGpio, GPIO_MODE_OUTPUT);
        }

        /**
         * @brief Converts several channels of one ADC, from AIN0 to AIN3.
         * @param[in] adc ADC to read
         * @param[in] channelMask Channels to convert, bit 0 = AIN0
         * @param[out] adcRaw ADC counts per channel. Channels outside the mask are left unchanged.
         */
        void scanAdc(Ads1115Adc &adc, uint8_t channelMask, int16_t (&adcRaw)[ADC_CHANNEL_COUNT])
        {
            for (uint8_t channel = 0; channel < ADC_CHANNEL_COUNT; channel++)
                if (channelMask & (1u << channel))
                    adcRaw[channel] = adc.measureRaw(channel);
        }

        /**
         * @brief Logs one line at the first access to a chip and one at each change, not one per scan.
         * @param[in] chipName Name in the log
         * @param[in] isFirstAccess true when the chip was never accessed before
         * @param[in] wasAnswering Result of the previous access
         * @param[in] isAnswering Result of this access
         */
        void logChipChange(const char *chipName, bool isFirstAccess, bool wasAnswering, bool isAnswering)
        {
            if (isAnswering && (isFirstAccess || !wasAnswering))
                ESP_LOGI(TAG, "%s answers", chipName);
            else if (!isAnswering && (isFirstAccess || wasAnswering))
                ESP_LOGW(TAG, "%s does not answer", chipName);
        }
    }

    ExtBoard::ExtBoard()
        : resistiveSender{io::ResistiveSender(SENDER_CONFIG), io::ResistiveSender(SENDER_CONFIG)},
          stateMutex(xSemaphoreCreateMutex()), filledGroups(xEventGroupCreate())
    {
        configASSERT(stateMutex != nullptr && filledGroups != nullptr);
    }

    // ---- Outputs and supplies ----

    esp_err_t ExtBoard::holdSafeState()
    {
        ESP_RETURN_ON_ERROR(makeOutput(CAN_TX_GPIO, 1), TAG, "CAN TX");
        for (gpio_num_t supplyGpio : SENSOR_SUPPLY_GPIO)
            ESP_RETURN_ON_ERROR(makeOutput(supplyGpio, SENSOR_SUPPLY_OFF_LEVEL), TAG, "sensor supply");
        ESP_RETURN_ON_ERROR(makeOutput(MAIN_5V_GPIO, 0), TAG, "main 5 V");
        for (gpio_num_t rangeGpio : SENDER_RANGE_GPIO)
            ESP_RETURN_ON_ERROR(makeOutput(rangeGpio, 0), TAG, "sender range");
        return ESP_OK;
    }

    esp_err_t ExtBoard::powerUp(const ExtSettings &newSettings)
    {
        ESP_RETURN_ON_ERROR(gpio_set_level(MAIN_5V_GPIO, 1), TAG, "main 5 V");
        vTaskDelay(pdMS_TO_TICKS(MAIN_5V_SETTLE_MS)); // It is the reference of both sensor supplies
        MutexGuard stateGuard(stateMutex);
        isMain5vOn = true;
        activeSettings = newSettings;
        driveSensorSupplies(newSettings);
        return ESP_OK;
    }

    void ExtBoard::powerDown()
    {
        MutexGuard stateGuard(stateMutex);
        isMain5vOn = false;
        for (gpio_num_t supplyGpio : SENSOR_SUPPLY_GPIO)
            gpio_set_level(supplyGpio, SENSOR_SUPPLY_OFF_LEVEL);
        gpio_set_level(MAIN_5V_GPIO, 0);
    }

    void ExtBoard::driveSensorSupplies(const ExtSettings &newSettings)
    {
        for (int sensorIndex = 0; sensorIndex < SENSOR_COUNT; sensorIndex++)
        {
            const bool isSupplyOn = isMain5vOn && newSettings.supplyEnabled[sensorIndex];
            gpio_set_level(SENSOR_SUPPLY_GPIO[sensorIndex], isSupplyOn ? SENSOR_SUPPLY_ON_LEVEL : SENSOR_SUPPLY_OFF_LEVEL);
        }
    }

    // ---- Start and access to the readings ----

    esp_err_t ExtBoard::startAcquisition()
    {
        ESP_RETURN_ON_ERROR(i2cdev_init(), TAG, "i2cdev");
        isU11Ready = adcU11.begin(I2C_PORT, U11_ADDRESS, I2C_SDA_GPIO, I2C_SCL_GPIO) == ESP_OK;
        isU12Ready = adcU12.begin(I2C_PORT, U12_ADDRESS, I2C_SDA_GPIO, I2C_SCL_GPIO) == ESP_OK;
        ESP_RETURN_ON_ERROR(inputExpander.begin({.chip = io::InputExpander::Chip::Tca9554,
                                                 .i2cPort = I2C_PORT,
                                                 .i2cAddress = EXPANDER_ADDRESS,
                                                 .sdaGpio = I2C_SDA_GPIO,
                                                 .sclGpio = I2C_SCL_GPIO}),
                            TAG, "expander");

        isPulseCaptureReady = pulseCaptureTimer.begin(MCPWM_GROUP) == ESP_OK;
        for (int pulseIndex = 0; pulseIndex < PULSE_COUNT && isPulseCaptureReady; pulseIndex++)
        {
            const io::PulseCapture::Config captureConfig = {.inputGpio = PULSE_GPIO[pulseIndex],
                                                            .timeoutMs = CONFIG_EXT_PULSE_TIMEOUT_MS};
            isPulseCaptureReady = pulseCapture[pulseIndex].begin(pulseCaptureTimer, captureConfig) == ESP_OK;
        }
        if (!isPulseCaptureReady)
            ESP_LOGE(TAG, "Pulse capture could not start");

        // The digital task comes first: the INT line needs its handle
        const bool areTasksCreated =
            xTaskCreatePinnedToCore(digitalTask, "EXP_ACQ", DIGITAL_TASK_STACK_BYTES, this, DIGITAL_TASK_PRIORITY,
                                    &digitalTaskHandle, TASK_CORE) == pdPASS &&
            xTaskCreatePinnedToCore(analogTask, "ADC_ACQ", ANALOG_TASK_STACK_BYTES, this, ANALOG_TASK_PRIORITY, nullptr,
                                    TASK_CORE) == pdPASS &&
            xTaskCreatePinnedToCore(pulseTask, "PULSE_ACQ", PULSE_TASK_STACK_BYTES, this, PULSE_TASK_PRIORITY, nullptr,
                                    TASK_CORE) == pdPASS;
        ESP_RETURN_ON_FALSE(areTasksCreated, ESP_ERR_NO_MEM, TAG, "acquisition tasks");
        if (inputExpander.attachInterrupt(EXPANDER_INT_GPIO, digitalTaskHandle, CONFIG_EXT_EXPANDER_DEBOUNCE_US) != ESP_OK)
            ESP_LOGW(TAG, "No expander interrupt, inputs are read every %u ms", (unsigned)DIGITAL_PERIOD_MS);
        return ESP_OK;
    }

    bool ExtBoard::waitFirstSnapshot(uint32_t timeoutMs) const
    {
        const EventBits_t allGroups = ANALOG_FILLED_BIT | DIGITAL_FILLED_BIT | PULSE_FILLED_BIT;
        const EventBits_t groupsAfterWait =
            xEventGroupWaitBits(filledGroups, allGroups, pdFALSE, pdTRUE, pdMS_TO_TICKS(timeoutMs));
        return (groupsAfterWait & allGroups) == allGroups;
    }

    SensorSnapshot ExtBoard::snapshot() const
    {
        MutexGuard stateGuard(stateMutex);
        SensorSnapshot snapshotCopy = latestSnapshot;
        snapshotCopy.settings = activeSettings;
        return snapshotCopy;
    }

    ExtSettings ExtBoard::settings() const
    {
        MutexGuard stateGuard(stateMutex);
        return activeSettings;
    }

    void ExtBoard::applySettings(const ExtSettings &newSettings)
    {
        {
            MutexGuard stateGuard(stateMutex);
            activeSettings = newSettings;
            activeSettings.enabledInputsMask &= ALL_INPUTS_MASK;
            driveSensorSupplies(activeSettings);
        }
        if (digitalTaskHandle != nullptr)
            xTaskNotifyGive(digitalTaskHandle); // The two other tasks follow within their period
    }

    void ExtBoard::setRangeMode(int senderIndex, io::RangeMode mode)
    {
        if (senderIndex < 0 || senderIndex >= SENDER_COUNT)
            return;
        MutexGuard stateGuard(stateMutex);
        senderRangeMode[senderIndex] = mode;
    }

    io::RangeMode ExtBoard::rangeMode(int senderIndex) const
    {
        if (senderIndex < 0 || senderIndex >= SENDER_COUNT)
            return io::RangeMode::Auto;
        MutexGuard stateGuard(stateMutex);
        return senderRangeMode[senderIndex];
    }

    // ---- Analog inputs ----

    void ExtBoard::analogTask(void *context)
    {
        auto *board = static_cast<ExtBoard *>(context);
        while (true)
        {
            board->scanAnalogInputs();
            vTaskDelay(pdMS_TO_TICKS(ANALOG_PAUSE_MS));
        }
    }

    void ExtBoard::switchRange(int senderIndex, io::SenderRange newRange)
    {
        gpio_set_level(SENDER_RANGE_GPIO[senderIndex], newRange == io::SenderRange::High ? 1 : 0);
        resistiveSender[senderIndex].setRange(newRange);
    }

    io::SenderReading ExtBoard::updateSender(int senderIndex, bool isMeasured, io::RangeMode mode, int16_t &senderRaw, int16_t referenceRaw)
    {
        io::ResistiveSender &sender = resistiveSender[senderIndex];
        if (!isMeasured)
        {
            if (sender.range() != io::SenderRange::Low)
                switchRange(senderIndex, io::SenderRange::Low);
            return {};
        }
        const io::SenderReading firstReading = sender.evaluate(senderRaw, referenceRaw);
        const io::SenderRange wantedRange = sender.wantedRange(firstReading, mode);
        if (wantedRange == firstReading.range)
            return firstReading;

        // Read again on the new range, so no snapshot ever holds a value from the wrong one
        ESP_LOGI(TAG, "Sender %c reads %.1f ohm, switching to the %s range", static_cast<char>('A' + senderIndex),
                 firstReading.resistanceOhm, wantedRange == io::SenderRange::High ? "high" : "low");
        switchRange(senderIndex, wantedRange);
        vTaskDelay(pdMS_TO_TICKS(RANGE_SETTLE_MS));
        senderRaw = adcU11.measureRaw(U11_SENDER_CHANNEL[senderIndex]);
        return sender.evaluate(senderRaw, referenceRaw);
    }

    void ExtBoard::scanAnalogInputs()
    {
        // Work on copies, so the mutex is not held during the conversions
        ExtSettings scanSettings;
        io::RangeMode scanRangeMode[SENDER_COUNT];
        {
            MutexGuard stateGuard(stateMutex);
            scanSettings = activeSettings;
            for (int senderIndex = 0; senderIndex < SENDER_COUNT; senderIndex++)
                scanRangeMode[senderIndex] = senderRangeMode[senderIndex];
        }

        int16_t u11Raw[ADC_CHANNEL_COUNT] = {}; // A channel that is not converted reads 0
        int16_t u12Raw[ADC_CHANNEL_COUNT] = {};
        SenderSnapshot senderSnapshots[SENDER_COUNT];
        if (isU11Ready)
            scanAdc(adcU11, u11ChannelMask(scanSettings), u11Raw);
        for (int senderIndex = 0; senderIndex < SENDER_COUNT; senderIndex++)
        {
            const bool isEnabled = scanSettings.isEnabled(inputAt(InputId::SenderA, senderIndex));
            int16_t &senderRaw = u11Raw[U11_SENDER_CHANNEL[senderIndex]];
            const io::SenderReading reading = updateSender(senderIndex, isEnabled && isU11Ready, scanRangeMode[senderIndex],
                                                           senderRaw, u11Raw[U11_RAIL_3V3_CHANNEL]);
            senderSnapshots[senderIndex] = makeSenderSnapshot(isEnabled, senderRaw, reading);
        }
        if (isU12Ready)
            scanAdc(adcU12, u12ChannelMask(scanSettings), u12Raw);
        const bool isU11Answering = isU11Ready && adcU11.isAnswering();
        const bool isU12Answering = isU12Ready && adcU12.isAnswering();

        {
            MutexGuard stateGuard(stateMutex);
            const bool isFirstScan = latestSnapshot.analogTimeUs == 0;
            logChipChange("U11", isFirstScan, latestSnapshot.health.isU11Answering, isU11Answering);
            logChipChange("U12", isFirstScan, latestSnapshot.health.isU12Answering, isU12Answering);
            latestSnapshot.health.isU11Answering = isU11Answering;
            latestSnapshot.health.isU12Answering = isU12Answering;

            for (int senderIndex = 0; senderIndex < SENDER_COUNT; senderIndex++)
                latestSnapshot.sender[senderIndex] = senderSnapshots[senderIndex];
            latestSnapshot.battery = makeVoltageReading(scanSettings.isEnabled(InputId::Battery), u11Raw[U11_BATTERY_CHANNEL],
                                                        VOLTAGE_DIVIDER_RATIO);
            latestSnapshot.rail3v3 = makeVoltageReading(true, u11Raw[U11_RAIL_3V3_CHANNEL], 1.0f);

            for (int sensorIndex = 0; sensorIndex < SENSOR_COUNT; sensorIndex++)
            {
                const bool isEnabled = scanSettings.isEnabled(inputAt(InputId::Sensor1, sensorIndex));
                const VoltageReading supply =
                    makeVoltageReading(true, u12Raw[U12_SOURCE_CHANNEL[sensorIndex]], VOLTAGE_DIVIDER_RATIO);
                latestSnapshot.sensorSupply[sensorIndex] = supply;
                latestSnapshot.sensor[sensorIndex] = makeSensorReading(isEnabled, scanSettings.supplyEnabled[sensorIndex],
                                                                       u12Raw[U12_SENSOR_CHANNEL[sensorIndex]], supply.voltageV);
            }
            latestSnapshot.analogTimeUs = esp_timer_get_time();
        }
        xEventGroupSetBits(filledGroups, ANALOG_FILLED_BIT);
    }

    // ---- Digital inputs ----

    void ExtBoard::digitalTask(void *context)
    {
        auto *board = static_cast<ExtBoard *>(context);
        while (true)
        {
            board->readDigitalInputs();
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(DIGITAL_PERIOD_MS));
        }
    }

    void ExtBoard::readDigitalInputs()
    {
        uint16_t pinLevels = 0;
        const bool isReadValid = inputExpander.read(pinLevels) == ESP_OK;
        {
            MutexGuard stateGuard(stateMutex);
            logChipChange("Expander", latestSnapshot.digitalTimeUs == 0, latestSnapshot.health.isExpanderAnswering, isReadValid);
            latestSnapshot.health.isExpanderAnswering = isReadValid;
            for (int pinIndex = 0; pinIndex < DIGITAL_COUNT; pinIndex++)
            {
                const bool isEnabled = activeSettings.isEnabled(inputAt(InputId::Low1, pinIndex));
                DigitalReading &digitalReading = latestSnapshot.digital[pinIndex];
                digitalReading = makeDigitalReading(isEnabled, isReadValid, pinLevels, pinIndex, digitalReading.isActive);
            }
            latestSnapshot.digitalTimeUs = esp_timer_get_time();
        }
        xEventGroupSetBits(filledGroups, DIGITAL_FILLED_BIT);
    }

    // ---- Pulse inputs ----

    void ExtBoard::pulseTask(void *context)
    {
        auto *board = static_cast<ExtBoard *>(context);
        TickType_t lastWakeTicks = xTaskGetTickCount();
        while (true)
        {
            board->readPulseInputs();
            xTaskDelayUntil(&lastWakeTicks, pdMS_TO_TICKS(PULSE_PERIOD_MS));
        }
    }

    void ExtBoard::readPulseInputs()
    {
        const ExtSettings currentSettings = settings();
        PulseSnapshot pulseSnapshots[PULSE_COUNT];
        bool areAllWorking = isPulseCaptureReady;
        for (int pulseIndex = 0; pulseIndex < PULSE_COUNT; pulseIndex++)
        {
            io::PulseCapture &capture = pulseCapture[pulseIndex];
            const bool isEnabled = currentSettings.isEnabled(inputAt(InputId::Pulse0, pulseIndex));
            bool isWorking = isPulseCaptureReady;
            if (isPulseCaptureReady && isEnabled != capture.isRunning())
                isWorking = (isEnabled ? capture.start() : capture.stop()) == ESP_OK;
            const io::PulseReading reading = isWorking ? capture.read() : io::PulseReading{};
            pulseSnapshots[pulseIndex] = makePulseSnapshot(isEnabled, isWorking, reading);
            areAllWorking = areAllWorking && isWorking;
        }
        {
            MutexGuard stateGuard(stateMutex);
            for (int pulseIndex = 0; pulseIndex < PULSE_COUNT; pulseIndex++)
                latestSnapshot.pulse[pulseIndex] = pulseSnapshots[pulseIndex];
            latestSnapshot.health.isPulseCaptureWorking = areAllWorking;
            latestSnapshot.pulseTimeUs = esp_timer_get_time();
        }
        xEventGroupSetBits(filledGroups, PULSE_FILLED_BIT);
    }
}
