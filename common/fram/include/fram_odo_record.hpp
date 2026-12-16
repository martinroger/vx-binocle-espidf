/**
 * @file fram_odo_record.hpp
 * @brief Odometer and trip record kept in the FRAM, and the rules for choosing between FRAM and NVS at boot.
 *
 * Two 32-byte slots at the start of the FRAM hold alternating copies of the record. Each write goes to the slot that
 * does not hold the newest record, so a write torn by a power cut leaves the previous record intact. A record is valid
 * when its magic and CRC-32 match; the valid record with the higher sequence number is the current one.
 *
 * Record layout, little endian:
 *   0  u32 magic "VXO1"
 *   4  u32 seq            incremented on every write
 *   8  u32 odometerM      odometer in metres
 *  12  u32 tripM          trip in metres
 *  16  u32 pendingPulses  speed pulses counted but not yet added to the odometer (less than 100 m)
 *  20  8 bytes reserved (0)
 *  28  u32 CRC-32 (IEEE, reflected) over bytes 0..27
 *
 * Pure C++ with no ESP-IDF dependency, so it builds on the host for unit tests.
 */

#pragma once

#include <cstddef>
#include <cstdint>

namespace vx::fram
{
    /** FM24CL16B capacity. */
    inline constexpr uint16_t SIZE_BYTES = 2048;
    /** Size of one odometer record. */
    inline constexpr uint16_t RECORD_SIZE = 32;
    /** FRAM byte address of each odometer slot. */
    inline constexpr uint16_t SLOT_ADDR[2] = {0x000, 0x020};
    /** "VXO1": record type and layout version 1. */
    inline constexpr uint32_t ODO_MAGIC = 0x314F5856;

    struct OdoRecord
    {
        uint32_t seq = 0;
        uint32_t odometerM = 0;
        uint32_t tripM = 0;
        uint32_t pendingPulses = 0;

        /** @return true when the stored values match, whatever the sequence numbers. */
        constexpr bool sameValues(const OdoRecord &o) const
        {
            return odometerM == o.odometerM && tripM == o.tripM && pendingPulses == o.pendingPulses;
        }
    };

    /** CRC-32 (IEEE 802.3, reflected, init and final XOR 0xFFFFFFFF). Bitwise: 28 bytes at 4 Hz needs no table. */
    constexpr uint32_t crc32(const uint8_t *data, std::size_t len)
    {
        uint32_t crc = 0xFFFFFFFFu;
        for (std::size_t i = 0; i < len; ++i)
        {
            crc ^= data[i];
            for (int b = 0; b < 8; ++b)
                crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
        return ~crc;
    }

    constexpr void put32(uint8_t *p, uint32_t v)
    {
        p[0] = static_cast<uint8_t>(v);
        p[1] = static_cast<uint8_t>(v >> 8);
        p[2] = static_cast<uint8_t>(v >> 16);
        p[3] = static_cast<uint8_t>(v >> 24);
    }

    constexpr uint32_t get32(const uint8_t *p)
    {
        return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
               (static_cast<uint32_t>(p[3]) << 24);
    }

    /** Serialise @p rec into @p out, CRC included. */
    constexpr void encode(const OdoRecord &rec, uint8_t (&out)[RECORD_SIZE])
    {
        for (auto &b : out)
            b = 0;
        put32(out + 0, ODO_MAGIC);
        put32(out + 4, rec.seq);
        put32(out + 8, rec.odometerM);
        put32(out + 12, rec.tripM);
        put32(out + 16, rec.pendingPulses);
        put32(out + 28, crc32(out, 28));
    }

    /** @return true and fill @p rec when @p in holds a record with the right magic and CRC. */
    constexpr bool decode(const uint8_t (&in)[RECORD_SIZE], OdoRecord &rec)
    {
        if (get32(in + 0) != ODO_MAGIC || get32(in + 28) != crc32(in, 28))
            return false;
        rec.seq = get32(in + 4);
        rec.odometerM = get32(in + 8);
        rec.tripM = get32(in + 12);
        rec.pendingPulses = get32(in + 16);
        return true;
    }

    /** @return true when sequence @p a is after @p b, across a 32-bit wrap. */
    constexpr bool isAfter(uint32_t a, uint32_t b)
    {
        return static_cast<int32_t>(a - b) > 0;
    }

    /** Decoded content of both slots. */
    struct SlotScan
    {
        bool valid[2] = {false, false};
        OdoRecord rec[2] = {};

        /** @return index of the slot holding the current record, or -1 when neither slot is valid. */
        constexpr int newest() const
        {
            if (valid[0] && valid[1])
                return isAfter(rec[1].seq, rec[0].seq) ? 1 : 0;
            if (valid[0])
                return 0;
            if (valid[1])
                return 1;
            return -1;
        }
    };

    /** @return the slot the next write goes to: the one not holding the current record. */
    constexpr int nextSlot(int newest)
    {
        return newest == 0 ? 1 : 0;
    }

    /** Outcome of the boot comparison between the FRAM record and the NVS backup. */
    struct BootChoice
    {
        OdoRecord value;    ///< values to run with (seq is the FRAM sequence to continue from)
        bool fromFram;      ///< true when the FRAM record won
        bool seedFram;      ///< true when the FRAM must be rewritten with @ref value
    };

    /**
     * Pick the odometer to run with. The FRAM record wins when it is valid and its odometer is not behind NVS, because
     * NVS is only written every km. Otherwise (blank, corrupt or replaced FRAM, or an FRAM that stopped being written)
     * NVS wins, without pending pulses, and the FRAM is reseeded from it. The odometer never goes backwards.
     */
    constexpr BootChoice chooseAtBoot(bool framValid, const OdoRecord &fram, uint32_t nvsOdometerM, uint32_t nvsTripM)
    {
        if (framValid && fram.odometerM >= nvsOdometerM)
            return BootChoice{fram, true, false};
        OdoRecord fromNvs;
        fromNvs.seq = framValid ? fram.seq : 0;
        fromNvs.odometerM = nvsOdometerM;
        fromNvs.tripM = nvsTripM;
        fromNvs.pendingPulses = 0;
        return BootChoice{fromNvs, false, true};
    }
}
