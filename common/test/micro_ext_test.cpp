// Host unit test for the parts of common/micro_ext that need no hardware: input table, NVS settings, ADC channels
// and the rules that fill the snapshot.
// Build and run from the repository root:
//   g++ -std=c++17 -Wall -Wextra -Werror -I common/test/stubs -I common/board_io/include -I common/micro_ext/include common/test/micro_ext_test.cpp -o /tmp/micro_ext_test && /tmp/micro_ext_test

#include "ext_inputs.hpp"
#include "ext_scan.hpp"
#include "ext_settings.hpp"
#include "ext_snapshot.hpp"

#include <cmath>
#include <cstdio>
#include <initializer_list>

using namespace vx::ext;
namespace io = vx::io;

static int failedChecks = 0;

#define CHECK(condition)                                                     \
    do                                                                       \
    {                                                                        \
        if (!(condition))                                                    \
        {                                                                    \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition); \
            failedChecks++;                                                  \
        }                                                                    \
    } while (0)

// Value types of the NVS stub, see common/test/stubs/nvs.h
static constexpr char NVS_TYPE_U8 = 'a';
static constexpr char NVS_TYPE_U32 = 'e';

/**
 * @brief Compares two values.
 * @param[in] actual Value to check
 * @param[in] expected Expected value
 * @param[in] tolerance Largest accepted difference (Default: 0.01)
 * @return true when they are close enough
 */
static bool isNear(float actual, float expected, float tolerance = 0.01f) { return std::fabs(actual - expected) <= tolerance; }

/**
 * @brief Finds the ADC counts of a voltage.
 * @param[in] pinV Voltage at the ADC pin
 * @return ADC counts
 */
static int16_t rawFromPinV(float pinV) { return static_cast<int16_t>(std::lround(pinV / ADC_VOLTS_PER_COUNT)); }

/**
 * @brief Builds settings that read only some inputs.
 * @param[in] enabledInputs Inputs to read
 * @return The settings, with both sensor supplies off
 */
static ExtSettings settingsWithOnly(std::initializer_list<InputId> enabledInputs)
{
    ExtSettings settings;
    settings.enabledInputsMask = 0;
    for (InputId input : enabledInputs)
        settings.setEnabled(input, true);
    return settings;
}

static void testInputTable()
{
    CHECK(ALL_INPUTS_MASK == 0xFFFF);
    ExtSettings settings;
    for (int inputIndex = 0; inputIndex < static_cast<int>(InputId::Count); inputIndex++)
        CHECK(settings.isEnabled(inputAt(InputId::SenderA, inputIndex)));
    CHECK(!settings.supplyEnabled[0] && !settings.supplyEnabled[1]);

    settings.setEnabled(InputId::Low3, false);
    CHECK(settings.enabledInputsMask == 0xFBFF);
    CHECK(!settings.isEnabled(InputId::Low3) && settings.isEnabled(InputId::Low2) && settings.isEnabled(InputId::Low4));
    settings.setEnabled(InputId::Low3, true);
    CHECK(settings.enabledInputsMask == ALL_INPUTS_MASK);

    CHECK(inputAt(InputId::Low1, 4) == InputId::High1);
    CHECK(settingsWithOnly({InputId::Sensor2}).isAnyEnabled(InputId::Sensor1, SENSOR_COUNT));
    CHECK(!settingsWithOnly({InputId::Pulse0}).isAnyEnabled(InputId::Sensor1, SENSOR_COUNT));
}

static void testSettingsOnBlankBoard()
{
    fake_nvs::store.clear();
    ExtSettings settings = settingsWithOnly({});
    settings.supplyEnabled[0] = true;
    CHECK(loadSettings(settings) == ESP_OK);
    CHECK(settings.enabledInputsMask == ALL_INPUTS_MASK && !settings.supplyEnabled[0] && !settings.supplyEnabled[1]);
    CHECK(fake_nvs::store.empty()); // Loading never writes
}

static void testSettingsRoundTrip()
{
    fake_nvs::store.clear();
    ExtSettings savedSettings = settingsWithOnly({InputId::SenderA, InputId::High4});
    savedSettings.supplyEnabled[1] = true;
    CHECK(saveSettings(savedSettings) == ESP_OK);

    ExtSettings loadedSettings;
    CHECK(loadSettings(loadedSettings) == ESP_OK);
    CHECK(loadedSettings.enabledInputsMask == savedSettings.enabledInputsMask);
    CHECK(!loadedSettings.supplyEnabled[0] && loadedSettings.supplyEnabled[1]);
}

static void testPartialAndDamagedSettings()
{
    // One key missing: its default, the others as saved
    fake_nvs::store.clear();
    fake_nvs::store[{keys::NS, keys::SUPPLY_EN[0]}] = {NVS_TYPE_U8, 1};
    ExtSettings settings;
    CHECK(loadSettings(settings) == ESP_OK);
    CHECK(settings.enabledInputsMask == ALL_INPUTS_MASK && settings.supplyEnabled[0] && !settings.supplyEnabled[1]);

    // Bits of inputs that do not exist are dropped, and a supply is on only for exactly 1
    fake_nvs::store[{keys::NS, keys::INPUTS_EN}] = {NVS_TYPE_U32, 0xFFFF0001};
    fake_nvs::store[{keys::NS, keys::SUPPLY_EN[1]}] = {NVS_TYPE_U8, 0xFF};
    CHECK(loadSettings(settings) == ESP_OK);
    CHECK(settings.enabledInputsMask == 1 && !settings.supplyEnabled[1]);

    // Wrong type: reported, and still usable
    fake_nvs::store[{keys::NS, keys::INPUTS_EN}] = {NVS_TYPE_U8, 0};
    CHECK(loadSettings(settings) == ESP_ERR_NVS_TYPE_MISMATCH);
    CHECK(settings.enabledInputsMask == ALL_INPUTS_MASK && settings.supplyEnabled[0]);
}

static void testScanChannels()
{
    CHECK(u11ChannelMask(ExtSettings{}) == 0b1111);
    CHECK(u12ChannelMask(ExtSettings{}) == 0b1111);

    // Everything off: the 3V3 rail and both sensor supplies are still read
    CHECK(u11ChannelMask(settingsWithOnly({})) == 0b1000);
    CHECK(u12ChannelMask(settingsWithOnly({})) == 0b0011);

    CHECK(u11ChannelMask(settingsWithOnly({InputId::SenderA})) == 0b1001);
    CHECK(u11ChannelMask(settingsWithOnly({InputId::SenderB})) == 0b1010);
    CHECK(u11ChannelMask(settingsWithOnly({InputId::Battery})) == 0b1100);
    CHECK(u12ChannelMask(settingsWithOnly({InputId::Sensor1})) == 0b1011); // The board wires number 2 before number 1
    CHECK(u12ChannelMask(settingsWithOnly({InputId::Sensor2})) == 0b0111);
}

static void testVoltageReading()
{
    CHECK(makeVoltageReading(false, rawFromPinV(2.0f), 1.0f).state == InputState::Disabled);
    const VoltageReading battery = makeVoltageReading(true, rawFromPinV(2.25f), VOLTAGE_DIVIDER_RATIO);
    CHECK(battery.state == InputState::Ok && isNear(battery.voltageV, 12.58f));
}

static void testSenderSnapshot()
{
    io::SenderReading reading;
    reading.resistanceOhm = 120.0f;
    const SenderSnapshot disabledSender = makeSenderSnapshot(false, rawFromPinV(1.0f), reading);
    CHECK(disabledSender.state == InputState::Disabled && disabledSender.resistanceOhm == 0.0f);

    const SenderSnapshot validSender = makeSenderSnapshot(true, rawFromPinV(1.0f), reading);
    CHECK(validSender.state == InputState::Ok && validSender.resistanceOhm == 120.0f && isNear(validSender.adcPinV, 1.0f));

    reading.isOpen = true;
    CHECK(makeSenderSnapshot(true, rawFromPinV(3.0f), reading).state == InputState::OpenCircuit);
}

static void testSensorReading()
{
    const int16_t sensorRaw = rawFromPinV(2.5f / VOLTAGE_DIVIDER_RATIO); // 2.5 V at the connector

    const SensorReading validSensor = makeSensorReading(true, true, sensorRaw, 5.0f);
    CHECK(validSensor.state == InputState::Ok);
    CHECK(isNear(validSensor.voltageV, 2.5f) && isNear(validSensor.supplyRatio, 0.5f));

    CHECK(makeSensorReading(false, true, sensorRaw, 5.0f).state == InputState::Disabled);
    CHECK(makeSensorReading(true, true, sensorRaw, 0.2f).state == InputState::Fault); // Supply on but missing

    // Supply off: the voltage is still shown, a ratio would mean nothing
    const SensorReading unpoweredSensor = makeSensorReading(true, false, sensorRaw, 0.0f);
    CHECK(unpoweredSensor.state == InputState::SupplyOff);
    CHECK(isNear(unpoweredSensor.voltageV, 2.5f) && unpoweredSensor.supplyRatio == 0.0f);
}

static void testPulseSnapshot()
{
    io::PulseReading reading;
    CHECK(makePulseSnapshot(true, true, reading).state == InputState::NoSignal);
    CHECK(makePulseSnapshot(true, false, reading).state == InputState::Fault);

    reading.hasSignal = true;
    reading.frequencyHz = 80.0f;
    const PulseSnapshot validPulse = makePulseSnapshot(true, true, reading);
    CHECK(validPulse.state == InputState::Ok && validPulse.frequencyHz == 80.0f);
    const PulseSnapshot disabledPulse = makePulseSnapshot(false, true, reading);
    CHECK(disabledPulse.state == InputState::Disabled && disabledPulse.frequencyHz == 0.0f);
}

static void testDigitalReading()
{
    constexpr uint16_t PIN_LEVELS = 0xEF; // Only P4, high 1, is pulled low
    constexpr int HIGH_1_PIN = 4;
    constexpr int LOW_1_PIN = 0;

    const DigitalReading activeInput = makeDigitalReading(true, true, PIN_LEVELS, HIGH_1_PIN, false);
    CHECK(activeInput.state == InputState::Ok && activeInput.isActive);
    CHECK(!makeDigitalReading(true, true, PIN_LEVELS, LOW_1_PIN, true).isActive);

    const DigitalReading disabledInput = makeDigitalReading(false, true, PIN_LEVELS, HIGH_1_PIN, true);
    CHECK(disabledInput.state == InputState::Disabled && !disabledInput.isActive);

    // A failed read keeps the last level
    const DigitalReading unreadInput = makeDigitalReading(true, false, PIN_LEVELS, LOW_1_PIN, true);
    CHECK(unreadInput.state == InputState::Fault && unreadInput.isActive);
}

static void testDegraded()
{
    const ExtSettings allInputs;
    CHECK(!isDegraded({true, true, true, true}, allInputs));
    CHECK(isDegraded({false, true, true, true}, allInputs));
    CHECK(isDegraded({true, false, true, true}, allInputs));
    CHECK(isDegraded({true, true, false, true}, allInputs));
    CHECK(isDegraded({true, true, true, false}, allInputs));

    // A silent chip whose inputs are all switched off does not count
    CHECK(!isDegraded({true, false, false, false}, settingsWithOnly({InputId::Battery})));
    CHECK(isDegraded({false, true, true, true}, settingsWithOnly({InputId::Battery})));
    CHECK(!isDegraded({false, false, false, false}, settingsWithOnly({})));
}

int main()
{
    testInputTable();
    testSettingsOnBlankBoard();
    testSettingsRoundTrip();
    testPartialAndDamagedSettings();
    testScanChannels();
    testVoltageReading();
    testSenderSnapshot();
    testSensorReading();
    testPulseSnapshot();
    testDigitalReading();
    testDegraded();
    if (failedChecks > 0)
        std::printf("%d check(s) failed\n", failedChecks);
    else
        std::printf("All checks passed\n");
    return failedChecks > 0 ? 1 : 0;
}
