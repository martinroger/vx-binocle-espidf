/**
 * @file ext_snapshot.hpp
 * @brief One copy of every reading of the board, and the rules that turn raw readings into it.
 *
 * Plain C++ with no ESP-IDF include, so it runs in host tests. The functions keep no state, so any task may call them.
 */

#pragma once

#include <cstdint>

#include "ext_inputs.hpp"
#include "pulse_meter.hpp"
#include "resistive_sender.hpp"

namespace vx::ext
{
    /** @brief What the value of an input means. */
    enum class InputState : uint8_t
    {
        NotReady,    ///< Not read yet
        Disabled,    ///< Switched off in the input table. The value means nothing.
        Ok,          ///< The value is valid
        Fault,       ///< Expander or pulse capture failed, or a sensor supply that should be on is missing
        NoSignal,    ///< Pulse input without pulses. A reading, not a fault.
        OpenCircuit, ///< Nothing connected to the sender input. A reading, not a fault.
        SupplyOff    ///< The 5 V supply of the sensor is switched off
    };

    /** @brief A plain voltage: battery, 3V3 rail or sensor supply. */
    struct VoltageReading
    {
        InputState state = InputState::NotReady;
        float voltageV = 0.0f; ///< Before the divider, so at the connector or on the rail
    };

    /** @brief A resistive sender. */
    struct SenderSnapshot
    {
        InputState state = InputState::NotReady;
        float adcPinV = 0.0f; ///< Voltage at the ADC pin
        float resistanceOhm = 0.0f;
        io::SenderRange range = io::SenderRange::Low;
    };

    /** @brief A 5 V sensor. */
    struct SensorReading
    {
        InputState state = InputState::NotReady;
        float voltageV = 0.0f;    ///< At the connector
        float supplyRatio = 0.0f; ///< Share of the sensor's own supply voltage
    };

    /** @brief A pulse input. */
    struct PulseSnapshot
    {
        InputState state = InputState::NotReady;
        float frequencyHz = 0.0f;
        float dutyRatio = 0.0f;  ///< Share of the period spent high, 0 to 1
        uint32_t pulseCount = 0; ///< Rising edges since boot
    };

    /** @brief An active low or active high input. */
    struct DigitalReading
    {
        InputState state = InputState::NotReady;
        bool isActive = false;
    };

    /**
     * @brief Whether each chip works.
     *
     * An ADC channel that could not be read is 0 counts, like on the interface board, and keeps the state Ok: only
     * isU11Answering and isU12Answering tell that the chip is gone.
     */
    struct ChipHealth
    {
        bool isU11Answering = false;        ///< ADC of the senders, the battery and the 3V3 rail
        bool isU12Answering = false;        ///< ADC of the 5 V sensors and their supplies
        bool isExpanderAnswering = false;   ///< Expander of the digital inputs
        bool isPulseCaptureWorking = false; ///< Capture hardware of the ESP32-S3
    };

    /**
     * @brief Every reading of the board at one moment.
     *
     * The analog, digital and pulse inputs are refreshed by three tasks, each at its own rate, so each group has its
     * own time stamp.
     */
    struct SensorSnapshot
    {
        int64_t analogTimeUs = 0;  ///< Time since boot of the last analog scan, 0 = never
        int64_t digitalTimeUs = 0; ///< Time since boot of the last expander read, 0 = never
        int64_t pulseTimeUs = 0;   ///< Time since boot of the last pulse reading, 0 = never

        SenderSnapshot sender[SENDER_COUNT]; ///< Sender A, then sender B
        VoltageReading battery;
        VoltageReading rail3v3;
        VoltageReading sensorSupply[SENSOR_COUNT]; ///< Output of the 5 V sensor supplies
        SensorReading sensor[SENSOR_COUNT];
        PulseSnapshot pulse[PULSE_COUNT];
        DigitalReading digital[DIGITAL_COUNT]; ///< Low 1 to 4, then High 1 to 4

        ChipHealth health;
        ExtSettings settings; ///< In force when the snapshot was copied
    };

    /** @brief ADS1115 at its 4.096 V full scale. */
    inline constexpr float ADC_VOLTS_PER_COUNT = 4.096f / 32767.0f;
    /** @brief 101k over 22k on the battery, sensor supply and sensor channels. */
    inline constexpr float VOLTAGE_DIVIDER_RATIO = 123.0f / 22.0f;
    /** @brief Below this, a sensor supply that is switched on is reported as a fault. */
    inline constexpr float SENSOR_SUPPLY_MIN_V = 1.0f;

    /**
     * @brief Converts ADC counts to the voltage at the ADC pin.
     * @param[in] adcRaw ADC counts
     * @return Voltage in volts
     */
    constexpr float adcRawToPinV(int16_t adcRaw) { return static_cast<float>(adcRaw) * ADC_VOLTS_PER_COUNT; }

    /**
     * @brief Builds the reading of a plain voltage.
     * @param[in] isEnabled Whether the input is read
     * @param[in] adcRaw ADC counts
     * @param[in] dividerRatio Voltage before the divider over voltage at the pin, 1 without a divider
     * @return Disabled, or Ok with the voltage
     */
    inline VoltageReading makeVoltageReading(bool isEnabled, int16_t adcRaw, float dividerRatio)
    {
        if (!isEnabled)
            return {InputState::Disabled, 0.0f};
        return {InputState::Ok, adcRawToPinV(adcRaw) * dividerRatio};
    }

    /**
     * @brief Builds the snapshot of a resistive sender.
     * @param[in] isEnabled Whether the input is read
     * @param[in] senderRaw ADC counts of the sender
     * @param[in] reading Resistance computed from the same counts
     * @return Disabled, OpenCircuit or Ok. The range is always filled.
     */
    inline SenderSnapshot makeSenderSnapshot(bool isEnabled, int16_t senderRaw, const io::SenderReading &reading)
    {
        SenderSnapshot senderSnapshot;
        senderSnapshot.range = reading.range;
        if (!isEnabled)
        {
            senderSnapshot.state = InputState::Disabled;
            return senderSnapshot;
        }
        senderSnapshot.state = reading.isOpen ? InputState::OpenCircuit : InputState::Ok;
        senderSnapshot.adcPinV = adcRawToPinV(senderRaw);
        senderSnapshot.resistanceOhm = reading.resistanceOhm;
        return senderSnapshot;
    }

    /**
     * @brief Builds the reading of a 5 V sensor.
     * @param[in] isEnabled Whether the input is read
     * @param[in] isSupplyEnabled Whether the 5 V supply of the sensor is switched on
     * @param[in] sensorRaw ADC counts of the sensor
     * @param[in] supplyV Measured voltage of its supply
     * @return Disabled, SupplyOff (with the voltage), Fault when the supply is missing (with the voltage), or Ok with
     *         the voltage and its ratio to the supply
     */
    inline SensorReading makeSensorReading(bool isEnabled, bool isSupplyEnabled, int16_t sensorRaw, float supplyV)
    {
        SensorReading sensorReading;
        if (!isEnabled)
        {
            sensorReading.state = InputState::Disabled;
            return sensorReading;
        }
        sensorReading.voltageV = adcRawToPinV(sensorRaw) * VOLTAGE_DIVIDER_RATIO;
        if (!isSupplyEnabled)
        {
            sensorReading.state = InputState::SupplyOff;
            return sensorReading;
        }
        if (supplyV < SENSOR_SUPPLY_MIN_V)
        {
            sensorReading.state = InputState::Fault;
            return sensorReading;
        }
        sensorReading.state = InputState::Ok;
        sensorReading.supplyRatio = sensorReading.voltageV / supplyV;
        return sensorReading;
    }

    /**
     * @brief Builds the snapshot of a pulse input.
     * @param[in] isEnabled Whether the input is read
     * @param[in] isCaptureWorking Whether the capture hardware could be started
     * @param[in] reading Result of the pulse meter
     * @return Disabled, Fault, NoSignal (with the pulse count) or Ok
     */
    inline PulseSnapshot makePulseSnapshot(bool isEnabled, bool isCaptureWorking, const io::PulseReading &reading)
    {
        PulseSnapshot pulseSnapshot;
        if (!isEnabled)
        {
            pulseSnapshot.state = InputState::Disabled;
            return pulseSnapshot;
        }
        if (!isCaptureWorking)
        {
            pulseSnapshot.state = InputState::Fault;
            return pulseSnapshot;
        }
        pulseSnapshot.state = reading.hasSignal ? InputState::Ok : InputState::NoSignal;
        pulseSnapshot.frequencyHz = reading.frequencyHz;
        pulseSnapshot.dutyRatio = reading.dutyRatio;
        pulseSnapshot.pulseCount = reading.pulseCount;
        return pulseSnapshot;
    }

    /**
     * @brief Builds the reading of a digital input. All eight inputs pull their expander pin low when active.
     * @param[in] isEnabled Whether the input is read
     * @param[in] isReadValid false when the expander could not be read
     * @param[in] pinLevels Expander pin levels, bit 0 = P0
     * @param[in] pinIndex Expander pin of the input
     * @param[in] wasActive Last known level, kept after a failed read
     * @return Disabled, Fault with the last known level, or Ok
     */
    inline DigitalReading makeDigitalReading(bool isEnabled, bool isReadValid, uint16_t pinLevels, int pinIndex, bool wasActive)
    {
        if (!isEnabled)
            return {InputState::Disabled, false};
        if (!isReadValid)
            return {InputState::Fault, wasActive};
        return {InputState::Ok, ((pinLevels >> pinIndex) & 1u) == 0};
    }

    /**
     * @brief Tells whether the board has a problem that matters.
     * @param[in] health State of the chips
     * @param[in] settings Settings in force
     * @return true when a chip fails and at least one input that needs it is read
     */
    inline bool isDegraded(const ChipHealth &health, const ExtSettings &settings)
    {
        constexpr int U11_INPUT_COUNT = SENDER_COUNT + 1; // Both senders and the battery
        return (!health.isU11Answering && settings.isAnyEnabled(InputId::SenderA, U11_INPUT_COUNT)) ||
               (!health.isU12Answering && settings.isAnyEnabled(InputId::Sensor1, SENSOR_COUNT)) ||
               (!health.isExpanderAnswering && settings.isAnyEnabled(InputId::Low1, DIGITAL_COUNT)) ||
               (!health.isPulseCaptureWorking && settings.isAnyEnabled(InputId::Pulse0, PULSE_COUNT));
    }
}
