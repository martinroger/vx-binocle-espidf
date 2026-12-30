// Host unit test for the JSON texts of the micro ext factory app, and for the text buffer of common/factory_core.
// Build and run from the repository root:
//   g++ -std=c++17 -Wall -Wextra -Werror -I common/factory_core/include -I common/board_io/include -I common/micro_ext/include -I "factory apps/micro ext factory app/main" common/test/ext_factory_json_test.cpp -o /tmp/ext_factory_json_test && /tmp/ext_factory_json_test

#include "live_json.hpp"

#include <cstdio>
#include <cstring>

using namespace vx::ext_factory;
namespace ext = vx::ext;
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

static constexpr int PULSE_GPIO[ext::PULSE_COUNT] = {17, 16, 15};
static constexpr io::RangeMode AUTO_RANGES[ext::SENDER_COUNT] = {io::RangeMode::Auto, io::RangeMode::Auto};

/** @brief Looks for a piece of text. @param[in] text Where to look @param[in] piece What to find @return true when found */
static bool contains(const char *text, const char *piece) { return std::strstr(text, piece) != nullptr; }

/** @brief Checks that braces and quotes are paired. @param[in] text JSON text @return true when they are */
static bool isBalanced(const char *text)
{
    int openBraces = 0;
    int quotes = 0;
    for (const char *character = text; *character != '\0'; character++)
    {
        openBraces += *character == '{' ? 1 : *character == '}' ? -1 : 0;
        quotes += *character == '"' ? 1 : 0;
        if (openBraces < 0)
            return false;
    }
    return openBraces == 0 && quotes % 2 == 0;
}

/** @brief A text that does not fit is dropped as a whole, and the buffer says so. */
static void testTextOverflow()
{
    vx::factory::JsonText<8> smallText;
    smallText.append("%d", 1234567);
    CHECK(smallText.isComplete());
    smallText.append("8");
    CHECK(!smallText.isComplete());
    CHECK(std::strcmp(smallText.text(), "1234567") == 0);
    smallText.clear();
    smallText.append("ok");
    CHECK(smallText.isComplete() && std::strcmp(smallText.text(), "ok") == 0);
}

/** @brief Each reading reaches the message under its own name. */
static void testLiveValues()
{
    ext::SensorSnapshot snapshot;
    snapshot.health = {true, true, true, true};
    snapshot.settings.supplyEnabled[0] = true;
    snapshot.sender[0] = {ext::InputState::Ok, 0.745f, 82.4f, io::SenderRange::Low};
    snapshot.sender[1] = {ext::InputState::OpenCircuit, 3.28f, 4000.0f, io::SenderRange::High};
    snapshot.battery = {ext::InputState::Ok, 13.82f};
    snapshot.sensor[0] = {ext::InputState::Ok, 2.51f, 0.5f};
    snapshot.sensor[1].state = ext::InputState::Disabled;
    snapshot.sensorSupply[1] = {ext::InputState::Ok, 0.01f};
    snapshot.pulse[1].state = ext::InputState::NoSignal;
    snapshot.pulse[0] = {ext::InputState::Ok, 122.4f, 0.5f, 42};
    snapshot.digital[4] = {ext::InputState::Ok, true};
    const io::RangeMode rangeModes[ext::SENDER_COUNT] = {io::RangeMode::Auto, io::RangeMode::High};

    LiveJson liveJson;
    writeLiveJson(snapshot, rangeModes, {CanState::Running, 1284}, liveJson);
    const char *text = liveJson.text();
    CHECK(liveJson.isComplete() && isBalanced(text));
    CHECK(contains(text, "\"sender_a\":{\"state\":\"ok\",\"pin_v\":0.745,\"ohm\":82.4,\"range\":\"low\",\"mode\":\"auto\"}"));
    CHECK(contains(text, "\"sender_b\":{\"state\":\"open_circuit\",\"pin_v\":3.280,\"ohm\":4000.0,\"range\":\"high\",\"mode\":\"high\"}"));
    CHECK(contains(text, "\"battery\":{\"state\":\"ok\",\"v\":13.82}"));
    CHECK(contains(text, "\"sensor_1\":{\"state\":\"ok\",\"v\":2.51,\"ratio\":0.50}"));
    CHECK(contains(text, "\"sensor_2\":{\"state\":\"disabled\""));
    CHECK(contains(text, "\"pulse_0\":{\"state\":\"ok\",\"hz\":122.4,\"duty_pct\":50.0,\"count\":42}"));
    CHECK(contains(text, "\"pulse_1\":{\"state\":\"no_signal\""));
    CHECK(contains(text, "\"high_1\":{\"state\":\"ok\",\"active\":true}"));
    CHECK(contains(text, "\"source_1\":{\"state\":\"not_ready\",\"v\":0.00,\"supply_on\":true}"));
    CHECK(contains(text, "\"source_2\":{\"state\":\"ok\",\"v\":0.01,\"supply_on\":false}"));
    CHECK(contains(text, "\"can\":{\"state\":\"running\",\"frames\":1284}"));
}

/** @brief A missing ADC is named, except on inputs that are not read. The other ADC is not affected. */
static void testMissingAdc()
{
    ext::SensorSnapshot snapshot;
    snapshot.health = {false, true, true, true};
    snapshot.sender[0].state = ext::InputState::Ok;
    snapshot.sender[1].state = ext::InputState::Disabled;
    snapshot.battery.state = ext::InputState::Ok;
    snapshot.sensor[0].state = ext::InputState::Ok;
    LiveJson liveJson;
    writeLiveJson(snapshot, AUTO_RANGES, {}, liveJson);
    CHECK(contains(liveJson.text(), "\"sender_a\":{\"state\":\"no_answer\""));
    CHECK(contains(liveJson.text(), "\"sender_b\":{\"state\":\"disabled\""));
    CHECK(contains(liveJson.text(), "\"battery\":{\"state\":\"no_answer\""));
    CHECK(contains(liveJson.text(), "\"sensor_1\":{\"state\":\"ok\""));
    CHECK(contains(liveJson.text(), "\"can\":{\"state\":\"not_started\",\"frames\":0}"));
}

/** @brief The longest message and the longest table fit their buffers. */
static void testLongestTexts()
{
    ext::SensorSnapshot snapshot;
    snapshot.health = {true, true, true, true};
    for (ext::SenderSnapshot &sender : snapshot.sender)
        sender = {ext::InputState::OpenCircuit, -4.096f, -99999.9f, io::SenderRange::High};
    snapshot.battery = {ext::InputState::OpenCircuit, -22.9f};
    snapshot.rail3v3 = {ext::InputState::OpenCircuit, -22.9f};
    for (ext::VoltageReading &source : snapshot.sensorSupply)
        source = {ext::InputState::OpenCircuit, -22.9f};
    for (ext::SensorReading &sensor : snapshot.sensor)
        sensor = {ext::InputState::OpenCircuit, -22.9f, -22.9f};
    for (ext::PulseSnapshot &pulse : snapshot.pulse)
        pulse = {ext::InputState::OpenCircuit, 40000000.0f, 1.0f, 4294967295u};
    for (ext::DigitalReading &digital : snapshot.digital)
        digital = {ext::InputState::OpenCircuit, false};
    LiveJson liveJson;
    writeLiveJson(snapshot, AUTO_RANGES, {CanState::NotStarted, 4294967295u}, liveJson);
    CHECK(liveJson.isComplete() && isBalanced(liveJson.text()));

    ext::ExtSettings allOff;
    allOff.enabledInputsMask = 0;
    InputTableJson tableJson;
    writeInputTableJson(allOff, false, PULSE_GPIO, tableJson);
    CHECK(tableJson.isComplete() && isBalanced(tableJson.text()));
    std::printf("longest live message %zu bytes, longest table %zu bytes\n", std::strlen(liveJson.text()), std::strlen(tableJson.text()));
}

/** @brief The table gives the pin and the switch of each input, and the two supplies. */
static void testInputTable()
{
    ext::ExtSettings settings;
    settings.setEnabled(ext::InputId::Pulse2, false);
    settings.supplyEnabled[1] = true;
    InputTableJson tableJson;
    writeInputTableJson(settings, true, PULSE_GPIO, tableJson);
    const char *text = tableJson.text();
    CHECK(contains(text, "{\"is_saved\":true,"));
    CHECK(contains(text, "\"sender_a\":{\"pin\":\"U11 AIN0\",\"read\":true}"));
    CHECK(contains(text, "\"sensor_1\":{\"pin\":\"U12 AIN3\",\"read\":true}"));
    CHECK(contains(text, "\"sensor_2\":{\"pin\":\"U12 AIN2\",\"read\":true}"));
    CHECK(contains(text, "\"pulse_2\":{\"pin\":\"GPIO 15\",\"read\":false}"));
    CHECK(contains(text, "\"high_4\":{\"pin\":\"P7\",\"read\":true}"));
    CHECK(contains(text, "\"supplies\":{\"sensor_1\":false,\"sensor_2\":true}"));
}

/** @brief Two tables are equal only when every switch is. */
static void testSettingsComparison()
{
    ext::ExtSettings firstSettings;
    ext::ExtSettings secondSettings;
    CHECK(firstSettings == secondSettings);
    secondSettings.setEnabled(ext::InputId::Low1, false);
    CHECK(!(firstSettings == secondSettings));
    secondSettings = firstSettings;
    secondSettings.supplyEnabled[1] = true;
    CHECK(!(firstSettings == secondSettings));
}

int main()
{
    testTextOverflow();
    testLiveValues();
    testMissingAdc();
    testLongestTexts();
    testInputTable();
    testSettingsComparison();
    if (failedChecks == 0)
        std::printf("All ext factory JSON tests passed\n");
    return failedChecks == 0 ? 0 : 1;
}
