/**
 * @file ext_snapshot.hpp
 * @brief One copy of every reading of the board, and the rules that turn raw readings into it.
 *
 * Plain C++ with no ESP-IDF include, so it runs in host tests.
 */

#pragma once

#include <cstdint>

#include "ext_inputs.hpp"
#include "pulse_meter.hpp"
#include "resistive_sender.hpp"

namespace vx::ext
{
    enum class InputState : uint8_t
    {
        NotReady,    ///< Not read yet
        Disabled,    ///< Switched off in the input table. The value means nothing.
        Ok,          ///< The value is valid
        Fault,       ///< The chip did not answer, or a sensor supply that should be on is missing
        NoSignal,    ///< Pulse input without pulses. A reading, not a fault.
        OpenCircuit, ///< Nothing connected to the sender input. A reading, not a fault.
        SupplyOff    ///< The 5 V supply of the sensor is switched off
    };

    struct VoltageReading
    {
        InputState state = InputState::NotReady;
        float volts = 0.0f;
    };
    struct SenderSnapshot
    {
        InputState state = InputState::NotReady;
        float volts = 0.0f; ///< At the ADC pin
        float ohm = 0.0f;
        io::SenderRange range = io::SenderRange::Low;
    };
    struct SensorReading
    {
        InputState state = InputState::NotReady;
        float volts = 0.0f; ///< At the connector
        float ratio = 0.0f; ///< Of the sensor's own supply voltage
    };
    struct PulseSnapshot
    {
        InputState state = InputState::NotReady;
        float hz = 0.0f;
        float duty = 0.0f; ///< 0 to 1
        uint32_t count = 0;
    };
    struct DigitalReading
    {
        InputState state = InputState::NotReady;
        bool isActive = false;
    };

    /** Whether each chip answered its last access. */
    struct ChipHealth
    {
        bool u11 = false;
        bool u12 = false;
        bool expander = false;
        bool pulseCapture = false;
    };

    /** The analog inputs, the digital inputs and the pulse inputs are refreshed by three tasks at their own rate. */
    struct SensorSnapshot
    {
        int64_t analogTimeUs = 0;
        int64_t digitalTimeUs = 0;
        int64_t pulseTimeUs = 0;

        SenderSnapshot sender[SENDER_COUNT];
        VoltageReading battery;
        VoltageReading rail3v3;
        VoltageReading source[SENSOR_COUNT]; ///< Output of the 5 V sensor supplies
        SensorReading sensor[SENSOR_COUNT];
        PulseSnapshot pulse[PULSE_COUNT];
        DigitalReading digital[DIGITAL_COUNT]; ///< Low 1 to 4, then High 1 to 4

        ChipHealth health;
        ExtSettings settings; ///< In force when the snapshot was copied
    };

    /** One ADC channel after a scan. */
    struct AdcSample
    {
        bool isValid = false;
        int16_t raw = 0;
    };

    inline constexpr float ADC_VOLTS_PER_COUNT = 4.096f / 32767.0f;
    /** 101k over 22k on the battery, source and sensor channels. */
    inline constexpr float DIVIDER = 123.0f / 22.0f;
    /** Below this, a sensor supply that is switched on is reported as a fault. */
    inline constexpr float SOURCE_MIN_V = 1.0f;

    constexpr float pinVolts(int16_t raw) { return static_cast<float>(raw) * ADC_VOLTS_PER_COUNT; }

    inline VoltageReading makeVoltage(bool enabled, const AdcSample &s, float scale)
    {
        if (!enabled)
            return {InputState::Disabled, 0.0f};
        if (!s.isValid)
            return {InputState::Fault, 0.0f};
        return {InputState::Ok, pinVolts(s.raw) * scale};
    }

    inline SenderSnapshot makeSender(bool enabled, const AdcSample &s, const AdcSample &ref, const io::SenderReading &r)
    {
        SenderSnapshot out;
        out.range = r.range;
        if (!enabled)
        {
            out.state = InputState::Disabled;
            return out;
        }
        if (!s.isValid || !ref.isValid)
        {
            out.state = InputState::Fault;
            return out;
        }
        out.state = r.isOpen ? InputState::OpenCircuit : InputState::Ok;
        out.volts = pinVolts(s.raw);
        out.ohm = r.ohm;
        return out;
    }

    inline SensorReading makeSensor(bool enabled, bool supplyOn, const AdcSample &s, const VoltageReading &source)
    {
        SensorReading out;
        if (!enabled)
        {
            out.state = InputState::Disabled;
            return out;
        }
        if (!s.isValid || source.state != InputState::Ok)
        {
            out.state = InputState::Fault;
            return out;
        }
        out.volts = pinVolts(s.raw) * DIVIDER;
        if (!supplyOn)
        {
            out.state = InputState::SupplyOff;
            return out;
        }
        if (source.volts < SOURCE_MIN_V)
        {
            out.state = InputState::Fault;
            return out;
        }
        out.state = InputState::Ok;
        out.ratio = out.volts / source.volts;
        return out;
    }

    inline PulseSnapshot makePulse(bool enabled, bool captureOk, const io::PulseReading &r)
    {
        PulseSnapshot out;
        if (!enabled)
        {
            out.state = InputState::Disabled;
            return out;
        }
        if (!captureOk)
        {
            out.state = InputState::Fault;
            return out;
        }
        out.state = r.hasSignal ? InputState::Ok : InputState::NoSignal;
        out.hz = r.hz;
        out.duty = r.duty;
        out.count = r.count;
        return out;
    }

    /** @param levels Expander pins, bit 0 = P0. All eight inputs pull their pin low when active. */
    inline DigitalReading makeDigital(bool enabled, bool chipOk, uint16_t levels, int pin)
    {
        if (!enabled)
            return {InputState::Disabled, false};
        if (!chipOk)
            return {InputState::Fault, false};
        return {InputState::Ok, ((levels >> pin) & 1u) == 0};
    }

    /** A silent chip degrades the board only when an input that needs it is read. */
    inline bool isDegraded(const ChipHealth &h, const ExtSettings &s)
    {
        return (!h.u11 && s.anyEnabled(InputId::SenderA, 3)) ||
               (!h.u12 && s.anyEnabled(InputId::Sensor1, SENSOR_COUNT)) ||
               (!h.expander && s.anyEnabled(InputId::Low1, DIGITAL_COUNT)) ||
               (!h.pulseCapture && s.anyEnabled(InputId::Pulse0, PULSE_COUNT));
    }
}
