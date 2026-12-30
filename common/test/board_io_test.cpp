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
static int64_t feed(PulseMeter &m, int64_t startUs, int periods, uint32_t periodUs, uint32_t highUs, uint32_t tickOffset = 0)
{
    int64_t t = startUs;
    for (int i = 0; i <= periods; i++)
    {
        m.onEdge(true, tickOffset + static_cast<uint32_t>(t) * TICKS_PER_US, t);
        if (i == periods)
            break;
        m.onEdge(false, tickOffset + static_cast<uint32_t>(t + highUs) * TICKS_PER_US, t + highUs);
        t += periodUs;
    }
    return t;
}

static void test_pulse_reading()
{
    PulseMeter m(1000000);
    CHECK(!m.read(CLOCK_HZ, 0).hasSignal);

    const int64_t last = feed(m, 5000, 10, 10000, 2500);
    const PulseReading r = m.read(CLOCK_HZ, last);
    CHECK(r.hasSignal);
    CHECK(near(r.hz, 100.0f));
    CHECK(near(r.duty, 0.25f));
    CHECK(r.count == 11);
}

static void test_one_edge_is_not_a_signal()
{
    PulseMeter m(1000000);
    m.onEdge(true, 123, 1000);
    CHECK(!m.read(CLOCK_HZ, 1000).hasSignal);
    CHECK(m.read(CLOCK_HZ, 1000).count == 1);

    // A falling edge first, when capture starts in the middle of a pulse
    PulseMeter n(1000000);
    n.onEdge(false, 50, 1000);
    n.onEdge(true, 100, 2000);
    CHECK(!n.read(CLOCK_HZ, 2000).hasSignal);
}

static void test_pulse_timeout()
{
    PulseMeter m(1000000);
    const int64_t last = feed(m, 0, 5, 10000, 5000);
    CHECK(m.read(CLOCK_HZ, last + 1000000).hasSignal);
    const PulseReading stale = m.read(CLOCK_HZ, last + 1000001);
    CHECK(!stale.hasSignal);
    CHECK(stale.hz == 0.0f);
    CHECK(stale.count == 6);

    // The gap must not come out as a period when pulses return
    const int64_t back = last + 3000000;
    m.onEdge(true, static_cast<uint32_t>(back) * TICKS_PER_US, back);
    CHECK(!m.read(CLOCK_HZ, back).hasSignal);
    m.onEdge(true, static_cast<uint32_t>(back + 20000) * TICKS_PER_US, back + 20000);
    CHECK(near(m.read(CLOCK_HZ, back + 20000).hz, 50.0f));
}

static void test_capture_timer_wrap()
{
    PulseMeter m(1000000);
    const int64_t last = feed(m, 0, 3, 10000, 5000, 0xFFFFFFFFu - 15000 * TICKS_PER_US); // Wraps during period 2
    CHECK(near(m.read(CLOCK_HZ, last).hz, 100.0f));
    CHECK(near(m.read(CLOCK_HZ, last).duty, 0.5f));
}

static void test_forget_keeps_count()
{
    PulseMeter m(1000000);
    const int64_t last = feed(m, 0, 3, 10000, 5000);
    m.forgetPeriod();
    CHECK(!m.read(CLOCK_HZ, last).hasSignal);
    CHECK(m.read(CLOCK_HZ, last).count == 4);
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
    test_one_edge_is_not_a_signal();
    test_pulse_timeout();
    test_capture_timer_wrap();
    test_forget_keeps_count();
    test_sender_resistance();
    test_sender_range_choice();
    test_sender_open_circuit();
    std::printf(failures ? "%d check(s) failed\n" : "All checks passed\n", failures);
    return failures ? 1 : 0;
}
