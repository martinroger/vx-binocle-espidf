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
#include <cstring>
#include <initializer_list>

using namespace vx::ext;
namespace io = vx::io;

static int failures = 0;

#define CHECK(cond)                                                          \
    do                                                                       \
    {                                                                        \
        if (!(cond))                                                         \
        {                                                                    \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
            failures++;                                                      \
        }                                                                    \
    } while (0)

static bool near(float a, float b, float tolerance = 0.01f) { return std::fabs(a - b) <= tolerance; }

static int16_t rawFor(float pinV) { return static_cast<int16_t>(std::lround(pinV / ADC_VOLTS_PER_COUNT)); }

static ExtSettings only(std::initializer_list<InputId> ids)
{
    ExtSettings s;
    s.inputsEn = 0;
    for (InputId id : ids)
        s.setEnabled(id, true);
    return s;
}

static void test_input_table()
{
    CHECK(ALL_INPUTS == 0xFFFF);
    ExtSettings s;
    for (int i = 0; i < static_cast<int>(InputId::Count); i++)
        CHECK(s.isEnabled(inputAt(InputId::SenderA, i)));
    CHECK(!s.supplyEn[0] && !s.supplyEn[1]);

    s.setEnabled(InputId::Low3, false);
    CHECK(s.inputsEn == 0xFBFF);
    CHECK(!s.isEnabled(InputId::Low3) && s.isEnabled(InputId::Low2) && s.isEnabled(InputId::Low4));
    s.setEnabled(InputId::Low3, true);
    CHECK(s.inputsEn == ALL_INPUTS);

    CHECK(inputAt(InputId::Low1, 4) == InputId::High1);
    CHECK(only({InputId::Sensor2}).anyEnabled(InputId::Sensor1, SENSOR_COUNT));
    CHECK(!only({InputId::Pulse0}).anyEnabled(InputId::Sensor1, SENSOR_COUNT));
}

static void test_settings_blank_board()
{
    fake_nvs::store.clear();
    ExtSettings s = only({});
    s.supplyEn[0] = true;
    CHECK(loadSettings(s) == ESP_OK);
    CHECK(s.inputsEn == ALL_INPUTS && !s.supplyEn[0] && !s.supplyEn[1]);
    CHECK(fake_nvs::store.empty()); // Loading never writes
}

static void test_settings_round_trip()
{
    fake_nvs::store.clear();
    ExtSettings saved = only({InputId::SenderA, InputId::High4});
    saved.supplyEn[1] = true;
    CHECK(saveSettings(saved) == ESP_OK);

    ExtSettings s;
    CHECK(loadSettings(s) == ESP_OK);
    CHECK(s.inputsEn == saved.inputsEn);
    CHECK(!s.supplyEn[0] && s.supplyEn[1]);
}

static void test_settings_partial_and_bad()
{
    // One key missing: its default, the others as saved
    fake_nvs::store.clear();
    fake_nvs::store[{keys::NS, keys::SUPPLY_EN[0]}] = {'a', 1};
    ExtSettings s;
    CHECK(loadSettings(s) == ESP_OK);
    CHECK(s.inputsEn == ALL_INPUTS && s.supplyEn[0] && !s.supplyEn[1]);

    // Bits of inputs that do not exist are dropped, and a supply is on only for exactly 1
    fake_nvs::store[{keys::NS, keys::INPUTS_EN}] = {'e', 0xFFFF0001};
    fake_nvs::store[{keys::NS, keys::SUPPLY_EN[1]}] = {'a', 0xFF};
    CHECK(loadSettings(s) == ESP_OK);
    CHECK(s.inputsEn == 1 && !s.supplyEn[1]);

    // Wrong type: reported, and still usable
    fake_nvs::store[{keys::NS, keys::INPUTS_EN}] = {'a', 0};
    CHECK(loadSettings(s) == ESP_ERR_NVS_TYPE_MISMATCH);
    CHECK(s.inputsEn == ALL_INPUTS && s.supplyEn[0]);

    CHECK(std::strlen(keys::NS) <= 15 && std::strlen(keys::INPUTS_EN) <= 15 && std::strlen(keys::SUPPLY_EN[0]) <= 15);
}

static void test_scan_channels()
{
    CHECK(u11Channels(ExtSettings{}) == 0b1111);
    CHECK(u12Channels(ExtSettings{}) == 0b1111);

    // Everything off: the 3V3 rail and both sensor supplies are still read
    CHECK(u11Channels(only({})) == 0b1000);
    CHECK(u12Channels(only({})) == 0b0011);

    CHECK(u11Channels(only({InputId::SenderA})) == 0b1001);
    CHECK(u11Channels(only({InputId::SenderB})) == 0b1010);
    CHECK(u11Channels(only({InputId::Battery})) == 0b1100);
    CHECK(u12Channels(only({InputId::Sensor1})) == 0b1011); // The board wires number 2 before number 1
    CHECK(u12Channels(only({InputId::Sensor2})) == 0b0111);
}

static void test_voltage()
{
    CHECK(makeVoltage(false, rawFor(2.0f), 1.0f).state == InputState::Disabled);
    const VoltageReading battery = makeVoltage(true, rawFor(2.25f), DIVIDER);
    CHECK(battery.state == InputState::Ok && near(battery.volts, 12.58f));
}

static void test_sender()
{
    io::SenderReading r;
    r.ohm = 120.0f;
    CHECK(makeSender(false, rawFor(1.0f), r).state == InputState::Disabled);
    CHECK(makeSender(false, rawFor(1.0f), r).ohm == 0.0f);
    const SenderSnapshot ok = makeSender(true, rawFor(1.0f), r);
    CHECK(ok.state == InputState::Ok && ok.ohm == 120.0f && near(ok.volts, 1.0f));
    r.isOpen = true;
    CHECK(makeSender(true, rawFor(3.0f), r).state == InputState::OpenCircuit);
}

static void test_sensor()
{
    const int16_t half = rawFor(2.5f / DIVIDER);

    const SensorReading ok = makeSensor(true, true, half, 5.0f);
    CHECK(ok.state == InputState::Ok && near(ok.volts, 2.5f) && near(ok.ratio, 0.5f));

    CHECK(makeSensor(false, true, half, 5.0f).state == InputState::Disabled);
    CHECK(makeSensor(true, true, half, 0.2f).state == InputState::Fault); // Supply on but missing

    // Supply off: the voltage is still shown, a ratio would mean nothing
    const SensorReading off = makeSensor(true, false, half, 0.0f);
    CHECK(off.state == InputState::SupplyOff && near(off.volts, 2.5f) && off.ratio == 0.0f);
}

static void test_pulse_and_digital()
{
    io::PulseReading p;
    CHECK(makePulse(true, true, p).state == InputState::NoSignal);
    CHECK(makePulse(true, false, p).state == InputState::Fault);
    p.hasSignal = true;
    p.hz = 80.0f;
    CHECK(makePulse(true, true, p).state == InputState::Ok && makePulse(true, true, p).hz == 80.0f);
    CHECK(makePulse(false, true, p).state == InputState::Disabled && makePulse(false, true, p).hz == 0.0f);

    const uint16_t levels = 0xEF; // Only P4, high 1, is pulled low
    CHECK(makeDigital(true, true, levels, 4, false).state == InputState::Ok);
    CHECK(makeDigital(true, true, levels, 4, false).isActive);
    CHECK(!makeDigital(true, true, levels, 0, true).isActive);
    CHECK(makeDigital(false, true, levels, 4, true).state == InputState::Disabled);
    CHECK(!makeDigital(false, true, levels, 4, true).isActive);
    // A failed read keeps the last level
    CHECK(makeDigital(true, false, levels, 0, true).state == InputState::Fault);
    CHECK(makeDigital(true, false, levels, 0, true).isActive);
}

static void test_degraded()
{
    const ExtSettings all;
    CHECK(!isDegraded({true, true, true, true}, all));
    CHECK(isDegraded({false, true, true, true}, all));
    CHECK(isDegraded({true, false, true, true}, all));
    CHECK(isDegraded({true, true, false, true}, all));
    CHECK(isDegraded({true, true, true, false}, all));

    // A silent chip whose inputs are all switched off does not count
    CHECK(!isDegraded({true, false, false, false}, only({InputId::Battery})));
    CHECK(isDegraded({false, true, true, true}, only({InputId::Battery})));
    CHECK(!isDegraded({false, false, false, false}, only({})));
}

int main()
{
    test_input_table();
    test_settings_blank_board();
    test_settings_round_trip();
    test_settings_partial_and_bad();
    test_scan_channels();
    test_voltage();
    test_sender();
    test_sensor();
    test_pulse_and_digital();
    test_degraded();
    std::printf(failures ? "%d check(s) failed\n" : "All checks passed\n", failures);
    return failures ? 1 : 0;
}
