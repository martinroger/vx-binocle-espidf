// Host unit test for common/board_io/include/pulse_meter.hpp and resistive_sender.hpp.
// Build and run from the repository root:
//   g++ -std=c++17 -Wall -Wextra -Werror -I common/board_io/include common/test/board_io_test.cpp -o /tmp/board_io_test && /tmp/board_io_test

#include "pulse_meter.hpp"
#include "resistive_sender.hpp"

#include <cmath>
#include <cstdio>

using namespace vx::io;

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

/**
 * @brief Compares two values.
 * @param[in] actual Value to check
 * @param[in] expected Expected value
 * @param[in] tolerance Largest accepted difference (Default: 0.01)
 * @return true when they are close enough
 */
static bool isNear(float actual, float expected, float tolerance = 0.01f) { return std::fabs(actual - expected) <= tolerance; }

static constexpr uint32_t CAPTURE_CLOCK_HZ = 80000000;
static constexpr uint32_t TICKS_PER_US = CAPTURE_CLOCK_HZ / 1000000;

/**
 * @brief Feeds a square wave to a meter. It ends with a rising edge, which closes the last period.
 * @param[in,out] meter Meter to feed
 * @param[in] startUs Time of the first rising edge
 * @param[in] periodCount Number of full periods
 * @param[in] periodUs Length of one period
 * @param[in] highTimeUs Time spent high in each period
 * @param[in] tickOffset Capture timer value at time 0 (Default: 0)
 * @return Time of the last rising edge, in microseconds
 */
static uint32_t feedSquareWave(PulseMeter &meter, uint32_t startUs, int periodCount, uint32_t periodUs, uint32_t highTimeUs,
                               uint32_t tickOffset = 0)
{
    uint32_t risingEdgeUs = startUs;
    for (int periodIndex = 0; periodIndex < periodCount; periodIndex++)
    {
        meter.onEdge(true, tickOffset + risingEdgeUs * TICKS_PER_US);
        meter.onEdge(false, tickOffset + (risingEdgeUs + highTimeUs) * TICKS_PER_US);
        risingEdgeUs += periodUs;
    }
    meter.onEdge(true, tickOffset + risingEdgeUs * TICKS_PER_US);
    return risingEdgeUs;
}

static void testPulseReading()
{
    PulseMeter meter;
    CHECK(!meter.read(CAPTURE_CLOCK_HZ).hasSignal);

    feedSquareWave(meter, 5000, 10, 10000, 2500);
    const PulseReading reading = meter.read(CAPTURE_CLOCK_HZ);
    CHECK(reading.hasSignal);
    CHECK(isNear(reading.frequencyHz, 100.0f));
    CHECK(isNear(reading.dutyRatio, 0.25f));
    CHECK(reading.pulseCount == 11);
}

static void testPulseTimeout()
{
    PulseMeter meter;
    const uint32_t lastRisingEdgeUs = feedSquareWave(meter, 0, 5, 10000, 5000);
    meter.onTimeout();
    const PulseReading stoppedReading = meter.read(CAPTURE_CLOCK_HZ);
    CHECK(!stoppedReading.hasSignal && stoppedReading.frequencyHz == 0.0f && stoppedReading.dutyRatio == 0.0f);
    CHECK(stoppedReading.pulseCount == 6);

    // As on the interface board: the 2 s without pulses count as one period, until the next rising edge
    meter.onEdge(true, (lastRisingEdgeUs + 2000000) * TICKS_PER_US);
    CHECK(meter.read(CAPTURE_CLOCK_HZ).hasSignal);
    CHECK(isNear(meter.read(CAPTURE_CLOCK_HZ).frequencyHz, 0.5f));
    meter.onEdge(true, (lastRisingEdgeUs + 2020000) * TICKS_PER_US);
    CHECK(isNear(meter.read(CAPTURE_CLOCK_HZ).frequencyHz, 50.0f));
}

static void testCaptureTimerWrap()
{
    PulseMeter meter;
    const uint32_t offsetThatWraps = 0xFFFFFFFFu - 15000 * TICKS_PER_US; // Wraps in the last period
    feedSquareWave(meter, 0, 2, 10000, 5000, offsetThatWraps);
    CHECK(isNear(meter.read(CAPTURE_CLOCK_HZ).frequencyHz, 100.0f));
    CHECK(isNear(meter.read(CAPTURE_CLOCK_HZ).dutyRatio, 0.5f));
}

static void testResetKeepsPulseCount()
{
    PulseMeter meter;
    feedSquareWave(meter, 0, 3, 10000, 5000);
    meter.reset();
    CHECK(!meter.read(CAPTURE_CLOCK_HZ).hasSignal);
    CHECK(meter.read(CAPTURE_CLOCK_HZ).pulseCount == 4);
}

static constexpr int16_t RAIL_RAW = 20000;

// Round numbers: resistance = range factor * sender counts / RAIL_RAW
static constexpr ResistiveSender::Config SENDER_CONFIG = {
    .lowRangeFactorOhm = 400.0f,
    .highRangeFactorOhm = 4000.0f,
    .correctionMultiplier = 1.0f,
    .switchToHighOhm = 300.0f,
    .switchToLowOhm = 275.0f,
    .openCircuitOhm = 3400.0f,
    .referenceMinRaw = 18000.0f,
    .referenceMaxRaw = 22000.0f,
    .referenceDefaultRaw = 20000.0f,
};

static void testSenderResistance()
{
    ResistiveSender sender(SENDER_CONFIG);
    CHECK(isNear(sender.evaluate(5000, RAIL_RAW).resistanceOhm, 100.0f));
    CHECK(isNear(sender.evaluate(5250, 21000).resistanceOhm, 100.0f)); // Follows the rail
    CHECK(isNear(sender.evaluate(5000, 0).resistanceOhm, 100.0f));     // Rail reading out of range: default used
    CHECK(isNear(sender.evaluate(5000, 30000).resistanceOhm, 100.0f));
    CHECK(sender.evaluate(-3, RAIL_RAW).resistanceOhm == 0.0f);

    sender.setRange(SenderRange::High);
    CHECK(isNear(sender.evaluate(5000, RAIL_RAW).resistanceOhm, 1000.0f));
}

static void testSenderRangeChoice()
{
    ResistiveSender sender(SENDER_CONFIG);
    const SenderReading reading280OhmLow = sender.evaluate(14000, RAIL_RAW);
    const SenderReading reading310OhmLow = sender.evaluate(15500, RAIL_RAW);
    CHECK(sender.wantedRange(reading280OhmLow, RangeMode::Auto) == SenderRange::Low);
    CHECK(sender.wantedRange(reading310OhmLow, RangeMode::Auto) == SenderRange::High);

    sender.setRange(SenderRange::High);
    const SenderReading reading280OhmHigh = sender.evaluate(1400, RAIL_RAW);
    const SenderReading reading270OhmHigh = sender.evaluate(1350, RAIL_RAW);
    CHECK(sender.wantedRange(reading280OhmHigh, RangeMode::Auto) == SenderRange::High); // Stays, no flapping
    CHECK(sender.wantedRange(reading270OhmHigh, RangeMode::Auto) == SenderRange::Low);

    CHECK(sender.wantedRange(reading280OhmHigh, RangeMode::Low) == SenderRange::Low);
    CHECK(sender.wantedRange(reading270OhmHigh, RangeMode::High) == SenderRange::High);
}

static void testSenderOpenCircuit()
{
    ResistiveSender sender(SENDER_CONFIG);
    CHECK(!sender.evaluate(20000, RAIL_RAW).isOpen); // The low range cannot tell
    sender.setRange(SenderRange::High);
    CHECK(sender.evaluate(17500, RAIL_RAW).isOpen); // 3500 ohm
    CHECK(!sender.evaluate(16500, RAIL_RAW).isOpen);
}

int main()
{
    testPulseReading();
    testPulseTimeout();
    testCaptureTimerWrap();
    testResetKeepsPulseCount();
    testSenderResistance();
    testSenderRangeChoice();
    testSenderOpenCircuit();
    if (failedChecks > 0)
        std::printf("%d check(s) failed\n", failedChecks);
    else
        std::printf("All checks passed\n");
    return failedChecks > 0 ? 1 : 0;
}
