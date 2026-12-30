/**
 * @file live_json.hpp
 * @brief The JSON texts of the micro ext factory app: the live message and the input table.
 *
 * Plain C++ with no ESP-IDF include, so it runs in host tests. The functions keep no state, so any task may call them.
 */

#pragma once

#include <cstddef>
#include <cstdint>

#include "ext_inputs.hpp"
#include "ext_scan.hpp"
#include "ext_snapshot.hpp"
#include "json_text.hpp"
#include "resistive_sender.hpp"

namespace vx::ext_factory
{
    /** @brief Where the input is connected. */
    enum class InputSource : uint8_t
    {
        AdcU11,   ///< pinNumber is the channel of U11
        AdcU12,   ///< pinNumber is the channel of U12
        Gpio,     ///< pinNumber is the GPIO, taken from the pulse pins given by the app
        Expander, ///< pinNumber is the expander pin
    };

    /** @brief Name of an input in the JSON texts, and its pin. */
    struct InputDescription
    {
        const char *name;
        InputSource source;
        uint8_t pinNumber;
    };

    inline constexpr int INPUT_COUNT = static_cast<int>(ext::InputId::Count);

    /** @brief Every input, in the order of InputId. The web page uses the same names. */
    inline constexpr InputDescription INPUTS[] = {
        {"sender_a", InputSource::AdcU11, ext::U11_SENDER_CHANNEL[0]},
        {"sender_b", InputSource::AdcU11, ext::U11_SENDER_CHANNEL[1]},
        {"battery", InputSource::AdcU11, ext::U11_BATTERY_CHANNEL},
        {"sensor_1", InputSource::AdcU12, ext::U12_SENSOR_CHANNEL[0]},
        {"sensor_2", InputSource::AdcU12, ext::U12_SENSOR_CHANNEL[1]},
        {"pulse_0", InputSource::Gpio, 0},
        {"pulse_1", InputSource::Gpio, 1},
        {"pulse_2", InputSource::Gpio, 2},
        {"low_1", InputSource::Expander, 0},
        {"low_2", InputSource::Expander, 1},
        {"low_3", InputSource::Expander, 2},
        {"low_4", InputSource::Expander, 3},
        {"high_1", InputSource::Expander, 4},
        {"high_2", InputSource::Expander, 5},
        {"high_3", InputSource::Expander, 6},
        {"high_4", InputSource::Expander, 7},
    };
    static_assert(sizeof(INPUTS) / sizeof(INPUTS[0]) == INPUT_COUNT);

    /** @brief State of the CAN controller. */
    enum class CanState : uint8_t
    {
        NotStarted, ///< The driver could not start
        Running,    ///< Connected to the bus. Says nothing about traffic.
        BusOff      ///< Stopped after too many errors, the driver is recovering
    };

    /** @brief What the live page shows about CAN. */
    struct CanStatus
    {
        CanState state = CanState::NotStarted;
        uint32_t receivedFrames = 0; ///< Since boot
    };

    /** @brief Large enough for the live message with every value at its longest. Checked by the host test. */
    using LiveJson = factory::JsonText<2560>;
    /** @brief Large enough for the input table. Checked by the host test. */
    using InputTableJson = factory::JsonText<1280>;

    /** @param[in] state State of an input @return Its name in the JSON texts */
    constexpr const char *inputStateName(ext::InputState state)
    {
        switch (state)
        {
        case ext::InputState::NotReady:
            return "not_ready";
        case ext::InputState::Disabled:
            return "disabled";
        case ext::InputState::Ok:
            return "ok";
        case ext::InputState::Fault:
            return "fault";
        case ext::InputState::NoSignal:
            return "no_signal";
        case ext::InputState::OpenCircuit:
            return "open_circuit";
        case ext::InputState::SupplyOff:
            return "supply_off";
        }
        return "fault";
    }

    /**
     * @brief Names the state of a value measured by an ADC. A missing ADC gives 0 counts and the state Ok, so its health
     *        is needed to tell that the value is meaningless.
     * @param[in] state State of the input
     * @param[in] isAdcAnswering Health of its ADC
     * @return Name of the state, or "no_answer" when the ADC is gone and the input is read
     */
    constexpr const char *adcStateName(ext::InputState state, bool isAdcAnswering)
    {
        const bool isRead = state != ext::InputState::Disabled && state != ext::InputState::NotReady;
        return isRead && !isAdcAnswering ? "no_answer" : inputStateName(state);
    }

    /** @param[in] range Range of a sender @return Its name in the JSON texts */
    constexpr const char *rangeName(io::SenderRange range) { return range == io::SenderRange::High ? "high" : "low"; }

    /** @param[in] mode Who chooses the range @return Its name in the JSON texts */
    constexpr const char *rangeModeName(io::RangeMode mode)
    {
        return mode == io::RangeMode::Auto ? "auto" : mode == io::RangeMode::High ? "high" : "low";
    }

    /** @param[in] state State of the CAN controller @return Its name in the JSON texts */
    constexpr const char *canStateName(CanState state)
    {
        return state == CanState::Running ? "running" : state == CanState::BusOff ? "bus_off" : "not_started";
    }

    /** @param[in] input Input to look up @return Its name in the JSON texts */
    constexpr const char *inputName(ext::InputId input) { return INPUTS[static_cast<int>(input)].name; }

    /**
     * @brief Writes the live message sent to the browsers.
     * @param[in] snapshot Every reading of the board
     * @param[in] rangeModes Who chooses the range of sender A and sender B
     * @param[in] canStatus State of the CAN controller
     * @param[out] liveJson Replaced by the message
     */
    inline void writeLiveJson(const ext::SensorSnapshot &snapshot, const io::RangeMode (&rangeModes)[ext::SENDER_COUNT],
                              const CanStatus &canStatus, LiveJson &liveJson)
    {
        const bool isU11Answering = snapshot.health.isU11Answering;
        const bool isU12Answering = snapshot.health.isU12Answering;
        liveJson.clear();
        liveJson.append("{\"type\":\"telemetry\",\"inputs\":{");
        for (int senderIndex = 0; senderIndex < ext::SENDER_COUNT; senderIndex++)
        {
            const ext::SenderSnapshot &sender = snapshot.sender[senderIndex];
            liveJson.append("\"%s\":{\"state\":\"%s\",\"pin_v\":%.3f,\"ohm\":%.1f,\"range\":\"%s\",\"mode\":\"%s\"},",
                            inputName(ext::inputAt(ext::InputId::SenderA, senderIndex)), adcStateName(sender.state, isU11Answering),
                            static_cast<double>(sender.adcPinV), static_cast<double>(sender.resistanceOhm),
                            rangeName(sender.range), rangeModeName(rangeModes[senderIndex]));
        }
        liveJson.append("\"%s\":{\"state\":\"%s\",\"v\":%.2f},", inputName(ext::InputId::Battery),
                        adcStateName(snapshot.battery.state, isU11Answering), static_cast<double>(snapshot.battery.voltageV));
        for (int sensorIndex = 0; sensorIndex < ext::SENSOR_COUNT; sensorIndex++)
        {
            const ext::SensorReading &sensor = snapshot.sensor[sensorIndex];
            liveJson.append("\"%s\":{\"state\":\"%s\",\"v\":%.2f,\"ratio\":%.2f},",
                            inputName(ext::inputAt(ext::InputId::Sensor1, sensorIndex)), adcStateName(sensor.state, isU12Answering),
                            static_cast<double>(sensor.voltageV), static_cast<double>(sensor.supplyRatio));
        }
        for (int pulseIndex = 0; pulseIndex < ext::PULSE_COUNT; pulseIndex++)
        {
            const ext::PulseSnapshot &pulse = snapshot.pulse[pulseIndex];
            liveJson.append("\"%s\":{\"state\":\"%s\",\"hz\":%.1f,\"duty_pct\":%.1f,\"count\":%lu},",
                            inputName(ext::inputAt(ext::InputId::Pulse0, pulseIndex)), inputStateName(pulse.state),
                            static_cast<double>(pulse.frequencyHz), static_cast<double>(pulse.dutyRatio * 100.0f),
                            static_cast<unsigned long>(pulse.pulseCount));
        }
        for (int digitalIndex = 0; digitalIndex < ext::DIGITAL_COUNT; digitalIndex++)
        {
            const ext::DigitalReading &digital = snapshot.digital[digitalIndex];
            liveJson.append("%s\"%s\":{\"state\":\"%s\",\"active\":%s}", digitalIndex == 0 ? "" : ",",
                            inputName(ext::inputAt(ext::InputId::Low1, digitalIndex)), inputStateName(digital.state),
                            digital.isActive ? "true" : "false");
        }
        liveJson.append("},\"rails\":{\"rail_3v3\":{\"state\":\"%s\",\"v\":%.2f}",
                        adcStateName(snapshot.rail3v3.state, isU11Answering), static_cast<double>(snapshot.rail3v3.voltageV));
        for (int sensorIndex = 0; sensorIndex < ext::SENSOR_COUNT; sensorIndex++)
        {
            const ext::VoltageReading &source = snapshot.sensorSupply[sensorIndex];
            liveJson.append(",\"source_%d\":{\"state\":\"%s\",\"v\":%.2f,\"supply_on\":%s}", sensorIndex + 1,
                            adcStateName(source.state, isU12Answering), static_cast<double>(source.voltageV),
                            snapshot.settings.supplyEnabled[sensorIndex] ? "true" : "false");
        }
        liveJson.append("},\"can\":{\"state\":\"%s\",\"frames\":%lu}}", canStateName(canStatus.state),
                        static_cast<unsigned long>(canStatus.receivedFrames));
    }

    /**
     * @brief Writes the input table, the reply of /api/inputs.
     * @param[in] settings Settings in force
     * @param[in] isSaved Whether NVS holds the same settings
     * @param[in] pulseGpio GPIO numbers of the pulse inputs
     * @param[out] tableJson Replaced by the table
     */
    inline void writeInputTableJson(const ext::ExtSettings &settings, bool isSaved, const int (&pulseGpio)[ext::PULSE_COUNT],
                                    InputTableJson &tableJson)
    {
        tableJson.clear();
        tableJson.append("{\"is_saved\":%s,\"inputs\":{", isSaved ? "true" : "false");
        for (int inputIndex = 0; inputIndex < INPUT_COUNT; inputIndex++)
        {
            const InputDescription &input = INPUTS[inputIndex];
            const bool isGpio = input.source == InputSource::Gpio;
            const char *pinPrefix = isGpio                                 ? "GPIO "
                                    : input.source == InputSource::AdcU11 ? "U11 AIN"
                                    : input.source == InputSource::AdcU12 ? "U12 AIN"
                                                                          : "P";
            tableJson.append("%s\"%s\":{\"pin\":\"%s%d\",\"read\":%s}", inputIndex == 0 ? "" : ",", input.name, pinPrefix,
                             isGpio ? pulseGpio[input.pinNumber] : input.pinNumber,
                             settings.isEnabled(static_cast<ext::InputId>(inputIndex)) ? "true" : "false");
        }
        tableJson.append("},\"supplies\":{");
        for (int sensorIndex = 0; sensorIndex < ext::SENSOR_COUNT; sensorIndex++)
            tableJson.append("%s\"%s\":%s", sensorIndex == 0 ? "" : ",", inputName(ext::inputAt(ext::InputId::Sensor1, sensorIndex)),
                             settings.supplyEnabled[sensorIndex] ? "true" : "false");
        tableJson.append("}}");
    }
}
