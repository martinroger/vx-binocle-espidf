// Host unit test for common/board_io/include/pulse_meter.hpp and resistive_sender.hpp.
// Build and run from the repository root:
//   g++ -std=c++17 -Wall -Wextra -Werror -I common/board_io/include common/test/board_io_test.cpp -o /tmp/board_io_test && /tmp/board_io_test

#include "pulse_meter.hpp"
#include "resistive_sender.hpp"

#include <cmath>
#include <cstdio>

using namespace vx::io;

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

static constexpr uint32_t CLOCK_HZ = 80000000;
static constexpr uint32_t TICKS_PER_US = CLOCK_HZ / 1000000;

/** Feeds @p periods of a square wave and returns the time of the last rising edge. */
static uint32_t feed(PulseMeter &m, uint32_t startUs, int periods, uint32_t periodUs, uint32_t highUs, uint32_t tickOffset = 0)
{
    uint32_t t = startUs;
    for (int i = 0; i < periods; i++, t += periodUs)
    {
        m.onEdge(true, tickOffset + t * TICKS_PER_US);
        m.onEdge(false, tickOffset + (t + highUs) * TICKS_PER_US);
    }
    m.onEdge(true, tickOffset + t * TICKS_PER_US);
    return t;
}

static void test_pulse_reading()
{
    PulseMeter m;
    CHECK(!m.read(CLOCK_HZ).hasSignal);

    feed(m, 5000, 10, 10000, 2500);
    const PulseReading r = m.read(CLOCK_HZ);
    CHECK(r.hasSignal);
    CHECK(near(r.hz, 100.0f));
    CHECK(near(r.duty, 0.25f));
    CHECK(r.count == 11);
}

static void test_pulse_timeout()
{
    PulseMeter m;
    const uint32_t last = feed(m, 0, 5, 10000, 5000);
    m.onTimeout();
    const PulseReading r = m.read(CLOCK_HZ);
    CHECK(!r.hasSignal && r.hz == 0.0f && r.duty == 0.0f);
    CHECK(r.count == 6);

    // As on the interface board: the 2 s without pulses count as one period, until the next rising edge
    m.onEdge(true, (last + 2000000) * TICKS_PER_US);
    CHECK(m.read(CLOCK_HZ).hasSignal);
    CHECK(near(m.read(CLOCK_HZ).hz, 0.5f));
    m.onEdge(true, (last + 2020000) * TICKS_PER_US);
    CHECK(near(m.read(CLOCK_HZ).hz, 50.0f));
}

static void test_capture_timer_wrap()
{
    PulseMeter m;
    feed(m, 0, 2, 10000, 5000, 0xFFFFFFFFu - 15000 * TICKS_PER_US); // Wraps in the last period
    CHECK(near(m.read(CLOCK_HZ).hz, 100.0f));
    CHECK(near(m.read(CLOCK_HZ).duty, 0.5f));
}

static void test_reset_keeps_count()
{
    PulseMeter m;
    feed(m, 0, 3, 10000, 5000);
    m.reset();
    CHECK(!m.read(CLOCK_HZ).hasSignal);
    CHECK(m.read(CLOCK_HZ).count == 4);
}

// Round numbers: 3V3 reads 20000 counts, so ohm = k * raw / 20000
static constexpr ResistiveSender::Config SENDER = {
    .kLow = 400.0f, .kHigh = 4000.0f, .correction = 1.0f,
    .switchToHighOhm = 300.0f, .switchToLowOhm = 275.0f, .openOhm = 3400.0f,
    .refMinRaw = 18000.0f, .refMaxRaw = 22000.0f, .refDefaultRaw = 20000.0f};

static void test_sender_resistance()
{
    ResistiveSender s(SENDER);
    CHECK(near(s.evaluate(5000, 20000).ohm, 100.0f));
    CHECK(near(s.evaluate(5250, 21000).ohm, 100.0f)); // Follows the rail
    CHECK(near(s.evaluate(5000, 0).ohm, 100.0f));     // Rail reading out of range: default used
    CHECK(near(s.evaluate(5000, 30000).ohm, 100.0f));
    CHECK(s.evaluate(-3, 20000).ohm == 0.0f);

    s.setRange(SenderRange::High);
    CHECK(near(s.evaluate(5000, 20000).ohm, 1000.0f));
}

static void test_sender_range_choice()
{
    ResistiveSender s(SENDER);
    CHECK(s.wantedRange(s.evaluate(14000, 20000), RangeMode::Auto) == SenderRange::Low);  // 280 ohm
    CHECK(s.wantedRange(s.evaluate(15500, 20000), RangeMode::Auto) == SenderRange::High); // 310 ohm

    s.setRange(SenderRange::High);
    CHECK(s.wantedRange(s.evaluate(1400, 20000), RangeMode::Auto) == SenderRange::High); // 280 ohm: stays, no flapping
    CHECK(s.wantedRange(s.evaluate(1350, 20000), RangeMode::Auto) == SenderRange::Low);  // 270 ohm

    CHECK(s.wantedRange(s.evaluate(1400, 20000), RangeMode::Low) == SenderRange::Low);
    CHECK(s.wantedRange(s.evaluate(10, 20000), RangeMode::High) == SenderRange::High);
}

static void test_sender_open_circuit()
{
    ResistiveSender s(SENDER);
    CHECK(!s.evaluate(20000, 20000).isOpen); // The low range cannot tell
    s.setRange(SenderRange::High);
    CHECK(s.evaluate(17500, 20000).isOpen); // 3500 ohm
    CHECK(!s.evaluate(16500, 20000).isOpen);
}

int main()
{
    test_pulse_reading();
    test_pulse_timeout();
    test_capture_timer_wrap();
    test_reset_keeps_count();
    test_sender_resistance();
    test_sender_range_choice();
    test_sender_open_circuit();
    std::printf(failures ? "%d check(s) failed\n" : "All checks passed\n", failures);
    return failures ? 1 : 0;
}
