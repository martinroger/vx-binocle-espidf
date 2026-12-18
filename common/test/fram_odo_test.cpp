// Host unit test for common/fram/include/fram_odo_record.hpp and fram_odo_slots.hpp.
// Build and run from the repository root:
//   g++ -std=c++17 -Wall -Wextra -Werror -I common/fram/include common/test/fram_odo_test.cpp -o /tmp/fram_test && /tmp/fram_test

#include "fram_odo_slots.hpp"

#include <cstdio>
#include <cstring>

using namespace vx::fram;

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

/** 2 kB memory standing in for the FM24CL16B. tearAfter > 0 stops the next write after that many bytes. */
struct FakeFram
{
    uint8_t mem[SIZE_BYTES] = {};
    int tearAfter = 0;
    bool failReads = false;

    int read(uint16_t addr, void *buf, size_t len)
    {
        if (failReads)
            return -1;
        std::memcpy(buf, mem + addr, len);
        return 0;
    }
    int write(uint16_t addr, const void *buf, size_t len)
    {
        size_t n = len;
        if (tearAfter > 0 && static_cast<size_t>(tearAfter) < len)
            n = static_cast<size_t>(tearAfter);
        std::memcpy(mem + addr, buf, n);
        tearAfter = 0;
        return 0;
    }
};

static OdoRecord rec(uint32_t odo, uint32_t trip, uint32_t pending = 0)
{
    OdoRecord r;
    r.odometerM = odo;
    r.tripM = trip;
    r.pendingPulses = pending;
    return r;
}

static void test_crc()
{
    const uint8_t check[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    CHECK(crc32(check, sizeof(check)) == 0xCBF43926u);
}

static void test_encode_decode()
{
    OdoRecord in = rec(123456789, 4321, 77);
    in.seq = 42;
    uint8_t raw[RECORD_SIZE];
    encode(in, raw);
    OdoRecord out;
    CHECK(decode(raw, out));
    CHECK(out.seq == 42 && out.odometerM == 123456789 && out.tripM == 4321 && out.pendingPulses == 77);

    // Any flipped bit, blank (0x00) and erased-looking (0xFF) memory are rejected
    for (size_t i = 0; i < RECORD_SIZE; ++i)
    {
        uint8_t bad[RECORD_SIZE];
        std::memcpy(bad, raw, RECORD_SIZE);
        bad[i] ^= 0x10;
        CHECK(!decode(bad, out));
    }
    uint8_t zeros[RECORD_SIZE] = {};
    CHECK(!decode(zeros, out));
    uint8_t ones[RECORD_SIZE];
    std::memset(ones, 0xFF, RECORD_SIZE);
    CHECK(!decode(ones, out));
}

static void test_sequence_wrap()
{
    CHECK(isAfter(1, 0));
    CHECK(!isAfter(0, 1));
    CHECK(isAfter(0, 0xFFFFFFFFu)); // wrap
    CHECK(!isAfter(5, 5));

    SlotScan s;
    s.valid[0] = s.valid[1] = true;
    s.rec[0].seq = 0xFFFFFFFFu;
    s.rec[1].seq = 0;
    CHECK(s.newest() == 1);
    s.valid[1] = false;
    CHECK(s.newest() == 0);
    s.valid[0] = false;
    CHECK(s.newest() == -1);
}

static void test_slots_alternate()
{
    FakeFram fram;
    OdoSlots<FakeFram> slots(fram);
    SlotScan scan;
    CHECK(slots.scan(scan) == 0);
    CHECK(scan.newest() == -1);

    for (uint32_t i = 1; i <= 5; ++i)
    {
        OdoRecord r = rec(1000 * i, 10 * i);
        CHECK(slots.save(r) == 0);
        CHECK(r.seq == i);
        CHECK(slots.scan(scan) == 0);
        CHECK(scan.newest() == static_cast<int>((i - 1) % 2)); // A, B, A, B, A
        CHECK(scan.rec[scan.newest()].odometerM == 1000 * i);
    }

    // A fresh store instance (reboot) continues the sequence in the other slot
    OdoSlots<FakeFram> again(fram);
    CHECK(again.scan(scan) == 0);
    OdoRecord r = rec(6000, 60);
    CHECK(again.save(r) == 0);
    CHECK(r.seq == 6);
    CHECK(again.scan(scan) == 0 && scan.newest() == 1 && scan.rec[1].odometerM == 6000);
}

static void test_torn_write_keeps_previous()
{
    FakeFram fram;
    OdoSlots<FakeFram> slots(fram);
    SlotScan scan;
    slots.scan(scan);
    OdoRecord a = rec(5000, 50);
    CHECK(slots.save(a) == 0); // slot A, seq 1
    OdoRecord b = rec(5100, 51);
    CHECK(slots.save(b) == 0); // slot B, seq 2

    // Power fails 12 bytes into the next write (slot A): verify fails, B stays current
    fram.tearAfter = 12;
    OdoRecord c = rec(5200, 52);
    CHECK(slots.save(c) == ERR_VERIFY);

    OdoSlots<FakeFram> reboot(fram);
    CHECK(reboot.scan(scan) == 0);
    CHECK(!scan.valid[0]);
    CHECK(scan.newest() == 1);
    CHECK(scan.rec[1].odometerM == 5100 && scan.rec[1].tripM == 51);
}

static void test_erase()
{
    FakeFram fram;
    OdoSlots<FakeFram> slots(fram);
    SlotScan scan;
    slots.scan(scan);
    OdoRecord r = rec(1, 1);
    slots.save(r);
    CHECK(slots.erase() == 0);
    CHECK(slots.scan(scan) == 0 && scan.newest() == -1);
}

static void test_read_error()
{
    FakeFram fram;
    fram.failReads = true;
    OdoSlots<FakeFram> slots(fram);
    SlotScan scan;
    CHECK(slots.scan(scan) != 0);
}

static void test_choose_at_boot()
{
    OdoRecord f = rec(10500, 300, 12);
    f.seq = 9;

    // FRAM ahead of NVS (normal: NVS only every km) -> FRAM, nothing to seed
    BootChoice c = chooseAtBoot(true, f, 10000, 0);
    CHECK(c.fromFram && !c.seedFram && c.value.odometerM == 10500 && c.value.tripM == 300 && c.value.pendingPulses == 12);

    // Equal odometer -> FRAM (newer trip and pending pulses)
    c = chooseAtBoot(true, f, 10500, 200);
    CHECK(c.fromFram && c.value.tripM == 300);

    // NVS ahead (FRAM stopped being written, or a used chip) -> NVS, FRAM reseeded, sequence continues
    c = chooseAtBoot(true, f, 20000, 7);
    CHECK(!c.fromFram && c.seedFram && c.value.odometerM == 20000 && c.value.tripM == 7 && c.value.pendingPulses == 0);
    CHECK(c.value.seq == 9);

    // Blank FRAM (new board) -> NVS, FRAM seeded
    c = chooseAtBoot(false, OdoRecord{}, 12345, 67);
    CHECK(!c.fromFram && c.seedFram && c.value.odometerM == 12345 && c.value.tripM == 67);

    // Blank FRAM and empty NVS -> zero, seeded
    c = chooseAtBoot(false, OdoRecord{}, 0, 0);
    CHECK(c.seedFram && c.value.odometerM == 0);
}

int main()
{
    test_crc();
    test_encode_decode();
    test_sequence_wrap();
    test_slots_alternate();
    test_torn_write_keeps_previous();
    test_erase();
    test_read_error();
    test_choose_at_boot();
    if (failures == 0)
        std::printf("fram_odo_test: all checks passed\n");
    return failures == 0 ? 0 : 1;
}
