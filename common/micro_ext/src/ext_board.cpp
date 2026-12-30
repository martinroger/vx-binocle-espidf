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

    static constexpr i2c_port_t I2C_PORT = I2C_NUM_0;
    static constexpr gpio_num_t SDA = static_cast<gpio_num_t>(CONFIG_EXT_I2C_SDA_PIN);
    static constexpr gpio_num_t SCL = static_cast<gpio_num_t>(CONFIG_EXT_I2C_SCL_PIN);
    static constexpr gpio_num_t EXPANDER_INT = static_cast<gpio_num_t>(CONFIG_EXT_EXPANDER_INT_PIN);
    static constexpr gpio_num_t CAN_TX = static_cast<gpio_num_t>(CONFIG_EXT_CAN_TX_PIN);
    static constexpr gpio_num_t MAIN_5V = static_cast<gpio_num_t>(CONFIG_EXT_5V_EN_PIN);
    static constexpr gpio_num_t SENSOR_SUPPLY[SENSOR_COUNT] = {static_cast<gpio_num_t>(CONFIG_EXT_SENSOR1_SUPPLY_PIN),
                                                               static_cast<gpio_num_t>(CONFIG_EXT_SENSOR2_SUPPLY_PIN)};
    static constexpr gpio_num_t SENDER_RANGE[SENDER_COUNT] = {static_cast<gpio_num_t>(CONFIG_EXT_SENDER_A_RANGE_PIN),
                                                              static_cast<gpio_num_t>(CONFIG_EXT_SENDER_B_RANGE_PIN)};
    static constexpr gpio_num_t PULSE[PULSE_COUNT] = {static_cast<gpio_num_t>(CONFIG_EXT_PULSE0_PIN),
                                                      static_cast<gpio_num_t>(CONFIG_EXT_PULSE1_PIN),
                                                      static_cast<gpio_num_t>(CONFIG_EXT_PULSE2_PIN)};

    static constexpr uint8_t U11_ADDRESS = 0x48;
    static constexpr uint8_t U12_ADDRESS = 0x49;
    static constexpr uint8_t EXPANDER_ADDRESS = 0x20;

    // The enable lines drive a transistor that pulls the regulator's enable pin low, so 1 is off
    static constexpr int SUPPLY_ON = 0;
    static constexpr int SUPPLY_OFF = 1;

    static constexpr uint32_t MAIN_5V_SETTLE_MS = 20;
    static constexpr uint32_t RANGE_SETTLE_MS = Ads1115Adc::CONVERSION_MS + 5;
    static constexpr uint32_t ANALOG_PAUSE_MS = 200; // Between two scans
    static constexpr uint32_t DIGITAL_PERIOD_MS = 200; // Also read at once when an input changes
    static constexpr uint32_t PULSE_PERIOD_MS = 25;

    static constexpr EventBits_t ANALOG_FILLED = 1 << 0;
    static constexpr EventBits_t DIGITAL_FILLED = 1 << 1;
    static constexpr EventBits_t PULSE_FILLED = 1 << 2;

    /** Same resistors as the interface board's fuel sender input, so the same factors. */
    static constexpr io::ResistiveSender::Config SENDER_CONFIG = {
        .kLow = static_cast<float>(COEFF_K_FACTOR_LOW_SENSE),
        .kHigh = static_cast<float>(COEFF_K_FACTOR_HI_SENSE),
        .correction = static_cast<float>(COEFF_FUEL_CORRECTION_MULT),
        .switchToHighOhm = static_cast<float>(COEFF_FUEL_SWITCH_TO_HI_R),
        .switchToLowOhm = static_cast<float>(COEFF_FUEL_SWITCH_TO_LOW_R),
        .openOhm = static_cast<float>(COEFF_FUEL_OC_R),
        .refMinRaw = static_cast<float>(COEFF_VREF_MIN_V) / ADC_VOLTS_PER_COUNT,
        .refMaxRaw = static_cast<float>(COEFF_VREF_MAX_V) / ADC_VOLTS_PER_COUNT,
        .refDefaultRaw = static_cast<float>(COEFF_VREF_DEFAULT_V) / ADC_VOLTS_PER_COUNT,
    };

    namespace
    {
        class Lock
        {
        public:
            explicit Lock(SemaphoreHandle_t m) : mutex(m) { xSemaphoreTake(mutex, portMAX_DELAY); }
            ~Lock() { xSemaphoreGive(mutex); }
            Lock(const Lock &) = delete;
            Lock &operator=(const Lock &) = delete;

        private:
            SemaphoreHandle_t mutex;
        };

        /** Sets the level before the direction, so the pin never drives the wrong level. */
        esp_err_t makeOutput(gpio_num_t pin, int level)
        {
            ESP_RETURN_ON_ERROR(gpio_reset_pin(pin), TAG, "reset GPIO %d", pin);
            ESP_RETURN_ON_ERROR(gpio_set_level(pin, level), TAG, "set GPIO %d", pin);
            return gpio_set_direction(pin, GPIO_MODE_OUTPUT);
        }

        /** Converts the channels in @p mask from AIN0 to AIN3. The others stay 0. */
        void scan(Ads1115Adc &adc, uint8_t mask, int16_t (&raw)[4])
        {
            for (uint8_t channel = 0; channel < 4; channel++)
                if (mask & (1u << channel))
                    raw[channel] = adc.measureRaw(channel);
        }

        /** One line at the first access and one at each change, not one per scan. */
        void logChange(const char *chip, bool isFirst, bool was, bool is)
        {
            if (is && (isFirst || !was))
                ESP_LOGI(TAG, "%s answers", chip);
            else if (!is && (isFirst || was))
                ESP_LOGW(TAG, "%s does not answer", chip);
        }
    }

    ExtBoard::ExtBoard()
        : sender{io::ResistiveSender(SENDER_CONFIG), io::ResistiveSender(SENDER_CONFIG)},
          mutex(xSemaphoreCreateMutex()), filled(xEventGroupCreate())
    {
        configASSERT(mutex != nullptr && filled != nullptr);
    }

    esp_err_t ExtBoard::holdSafeState()
    {
        ESP_RETURN_ON_ERROR(makeOutput(CAN_TX, 1), TAG, "CAN TX");
        for (gpio_num_t pin : SENSOR_SUPPLY)
            ESP_RETURN_ON_ERROR(makeOutput(pin, SUPPLY_OFF), TAG, "sensor supply");
        ESP_RETURN_ON_ERROR(makeOutput(MAIN_5V, 0), TAG, "main 5 V");
        for (gpio_num_t pin : SENDER_RANGE)
            ESP_RETURN_ON_ERROR(makeOutput(pin, 0), TAG, "sender range");
        return ESP_OK;
    }

    esp_err_t ExtBoard::powerUp(const ExtSettings &settings)
    {
        ESP_RETURN_ON_ERROR(gpio_set_level(MAIN_5V, 1), TAG, "main 5 V");
        vTaskDelay(pdMS_TO_TICKS(MAIN_5V_SETTLE_MS)); // It is the reference of both sensor supplies
        Lock lock(mutex);
        isPowered = true;
        active = settings;
        driveSupplies(settings);
        return ESP_OK;
    }

    void ExtBoard::powerDown()
    {
        Lock lock(mutex);
        isPowered = false;
        for (gpio_num_t pin : SENSOR_SUPPLY)
            gpio_set_level(pin, SUPPLY_OFF);
        gpio_set_level(MAIN_5V, 0);
    }

    void ExtBoard::driveSupplies(const ExtSettings &s)
    {
        for (int i = 0; i < SENSOR_COUNT; i++)
            gpio_set_level(SENSOR_SUPPLY[i], isPowered && s.supplyEn[i] ? SUPPLY_ON : SUPPLY_OFF);
    }

    esp_err_t ExtBoard::startAcquisition()
    {
        ESP_RETURN_ON_ERROR(i2cdev_init(), TAG, "i2cdev");
        u11Ready = u11.begin(I2C_PORT, U11_ADDRESS, SDA, SCL) == ESP_OK;
        u12Ready = u12.begin(I2C_PORT, U12_ADDRESS, SDA, SCL) == ESP_OK;
        ESP_RETURN_ON_ERROR(expander.begin({.chip = io::InputExpander::Chip::Tca9554,
                                            .port = I2C_PORT,
                                            .address = EXPANDER_ADDRESS,
                                            .sda = SDA,
                                            .scl = SCL}),
                            TAG, "expander");

        captureReady = captureTimer.begin(0) == ESP_OK;
        for (int i = 0; i < PULSE_COUNT && captureReady; i++)
            captureReady = capture[i].begin(captureTimer, {.gpio = PULSE[i], .timeoutMs = CONFIG_EXT_PULSE_TIMEOUT_MS}) == ESP_OK;
        if (!captureReady)
            ESP_LOGE(TAG, "Pulse capture could not start");

        // The digital task comes first: the INT line needs its handle
        ESP_RETURN_ON_FALSE(xTaskCreate(digitalTask, "EXP_ACQ", 3072, this, 4, &digitalTaskHandle) == pdPASS &&
                                xTaskCreate(analogTask, "ADC_ACQ", 4096, this, 5, nullptr) == pdPASS &&
                                xTaskCreate(pulseTask, "PULSE_ACQ", 3072, this, 4, nullptr) == pdPASS,
                            ESP_ERR_NO_MEM, TAG, "acquisition tasks");
        if (expander.attachInterrupt(EXPANDER_INT, digitalTaskHandle, CONFIG_EXT_EXPANDER_DEBOUNCE_US) != ESP_OK)
            ESP_LOGW(TAG, "No expander interrupt, inputs are read every %u ms", (unsigned)DIGITAL_PERIOD_MS);
        return ESP_OK;
    }

    bool ExtBoard::waitFirstSnapshot(uint32_t timeoutMs) const
    {
        const EventBits_t all = ANALOG_FILLED | DIGITAL_FILLED | PULSE_FILLED;
        return (xEventGroupWaitBits(filled, all, pdFALSE, pdTRUE, pdMS_TO_TICKS(timeoutMs)) & all) == all;
    }

    SensorSnapshot ExtBoard::snapshot() const
    {
        Lock lock(mutex);
        SensorSnapshot copy = latest;
        copy.settings = active;
        return copy;
    }

    ExtSettings ExtBoard::settings() const
    {
        Lock lock(mutex);
        return active;
    }

    void ExtBoard::applySettings(const ExtSettings &settings)
    {
        {
            Lock lock(mutex);
            active = settings;
            active.inputsEn &= ALL_INPUTS;
            driveSupplies(active);
        }
        if (digitalTaskHandle != nullptr)
            xTaskNotifyGive(digitalTaskHandle); // The two other tasks follow within their period
    }

    void ExtBoard::setRangeMode(int index, io::RangeMode mode)
    {
        if (index < 0 || index >= SENDER_COUNT)
            return;
        Lock lock(mutex);
        rangeMode[index] = mode;
    }

    // ---- Analog inputs ----

    void ExtBoard::analogTask(void *self)
    {
        while (true)
        {
            static_cast<ExtBoard *>(self)->scanAnalog();
            vTaskDelay(pdMS_TO_TICKS(ANALOG_PAUSE_MS));
        }
    }

    void ExtBoard::switchRange(int index, io::SenderRange range)
    {
        gpio_set_level(SENDER_RANGE[index], range == io::SenderRange::High ? 1 : 0);
        sender[index].setRange(range);
    }

    io::SenderReading ExtBoard::updateSender(int index, bool enabled, io::RangeMode mode, int16_t &raw, int16_t refRaw)
    {
        if (!enabled)
        {
            if (sender[index].range() != io::SenderRange::Low)
                switchRange(index, io::SenderRange::Low);
            return {};
        }
        const io::SenderReading reading = sender[index].evaluate(raw, refRaw);
        const io::SenderRange wanted = sender[index].wantedRange(reading, mode);
        if (wanted == reading.range)
            return reading;

        // Read again on the new range, so no snapshot ever holds a value from the wrong one
        ESP_LOGI(TAG, "Sender %c reads %.1f ohm, switching to the %s range", static_cast<char>('A' + index), reading.ohm,
                 wanted == io::SenderRange::High ? "high" : "low");
        switchRange(index, wanted);
        vTaskDelay(pdMS_TO_TICKS(RANGE_SETTLE_MS));
        raw = u11.measureRaw(U11_SENDER[index]);
        return sender[index].evaluate(raw, refRaw);
    }

    void ExtBoard::scanAnalog()
    {
        ExtSettings s;
        io::RangeMode mode[SENDER_COUNT];
        {
            Lock lock(mutex);
            s = active;
            for (int i = 0; i < SENDER_COUNT; i++)
                mode[i] = rangeMode[i];
        }

        int16_t raw11[4] = {}, raw12[4] = {};
        SenderSnapshot senders[SENDER_COUNT];
        if (u11Ready)
            scan(u11, u11Channels(s), raw11);
        for (int i = 0; i < SENDER_COUNT; i++)
        {
            const bool enabled = s.isEnabled(inputAt(InputId::SenderA, i));
            int16_t &raw = raw11[U11_SENDER[i]];
            const io::SenderReading r = updateSender(i, enabled && u11Ready, mode[i], raw, raw11[U11_RAIL_3V3]);
            senders[i] = makeSender(enabled, raw, r);
        }
        if (u12Ready)
            scan(u12, u12Channels(s), raw12);
        const bool u11Ok = u11Ready && u11.isAnswering();
        const bool u12Ok = u12Ready && u12.isAnswering();

        {
            Lock lock(mutex);
            const bool isFirst = latest.analogTimeUs == 0;
            logChange("U11", isFirst, latest.health.u11, u11Ok);
            logChange("U12", isFirst, latest.health.u12, u12Ok);
            latest.health.u11 = u11Ok;
            latest.health.u12 = u12Ok;
            for (int i = 0; i < SENDER_COUNT; i++)
                latest.sender[i] = senders[i];
            latest.battery = makeVoltage(s.isEnabled(InputId::Battery), raw11[U11_BATTERY], DIVIDER);
            latest.rail3v3 = makeVoltage(true, raw11[U11_RAIL_3V3], 1.0f);
            for (int i = 0; i < SENSOR_COUNT; i++)
            {
                latest.source[i] = makeVoltage(true, raw12[U12_SOURCE[i]], DIVIDER);
                latest.sensor[i] = makeSensor(s.isEnabled(inputAt(InputId::Sensor1, i)), s.supplyEn[i],
                                              raw12[U12_SENSOR[i]], latest.source[i].volts);
            }
            latest.analogTimeUs = esp_timer_get_time();
        }
        xEventGroupSetBits(filled, ANALOG_FILLED);
    }

    // ---- Digital inputs ----

    void ExtBoard::digitalTask(void *self)
    {
        while (true)
        {
            static_cast<ExtBoard *>(self)->readDigital();
            ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(DIGITAL_PERIOD_MS));
        }
    }

    void ExtBoard::readDigital()
    {
        uint16_t levels = 0;
        const bool ok = expander.read(levels) == ESP_OK;
        {
            Lock lock(mutex);
            logChange("Expander", latest.digitalTimeUs == 0, latest.health.expander, ok);
            latest.health.expander = ok;
            for (int i = 0; i < DIGITAL_COUNT; i++)
                latest.digital[i] = makeDigital(active.isEnabled(inputAt(InputId::Low1, i)), ok, levels, i, latest.digital[i].isActive);
            latest.digitalTimeUs = esp_timer_get_time();
        }
        xEventGroupSetBits(filled, DIGITAL_FILLED);
    }

    // ---- Pulse inputs ----

    void ExtBoard::pulseTask(void *self)
    {
        TickType_t wake = xTaskGetTickCount();
        while (true)
        {
            static_cast<ExtBoard *>(self)->readPulses();
            xTaskDelayUntil(&wake, pdMS_TO_TICKS(PULSE_PERIOD_MS));
        }
    }

    void ExtBoard::readPulses()
    {
        const ExtSettings s = settings();
        PulseSnapshot pulses[PULSE_COUNT];
        bool allOk = captureReady;
        for (int i = 0; i < PULSE_COUNT; i++)
        {
            const bool enabled = s.isEnabled(inputAt(InputId::Pulse0, i));
            bool ok = captureReady;
            if (captureReady && enabled != capture[i].isRunning())
                ok = (enabled ? capture[i].start() : capture[i].stop()) == ESP_OK;
            pulses[i] = makePulse(enabled, ok, ok ? capture[i].read() : io::PulseReading{});
            allOk = allOk && ok;
        }
        {
            Lock lock(mutex);
            for (int i = 0; i < PULSE_COUNT; i++)
                latest.pulse[i] = pulses[i];
            latest.health.pulseCapture = allOk;
            latest.pulseTimeUs = esp_timer_get_time();
        }
        xEventGroupSetBits(filled, PULSE_FILLED);
    }
}
