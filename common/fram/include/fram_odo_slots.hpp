/**
 * @file fram_odo_slots.hpp
 * @brief Dual-slot odometer store over any byte-addressed memory (the FM24CL16B on target, a buffer in host tests).
 *
 * Chip must provide `int read(uint16_t addr, void *buf, size_t len)` and `int write(uint16_t addr, const void *buf,
 * size_t len)` returning 0 on success (esp_err_t on target). Not thread-safe: callers serialise.
 */

#pragma once

#include <cstring>

#include "fram_odo_record.hpp"

namespace vx::fram
{
    /** Returned by save() when the read-back differs from what was written (ESP_ERR_INVALID_CRC). */
    inline constexpr int ERR_VERIFY = 0x109;

    template <class Chip>
    class OdoSlots
    {
    public:
        explicit OdoSlots(Chip &chip) : chip_(chip) {}

        /** Read and decode both slots, and remember which one is current. */
        int scan(SlotScan &out)
        {
            out = SlotScan{};
            for (int s = 0; s < 2; ++s)
            {
                uint8_t raw[RECORD_SIZE];
                const int err = chip_.read(SLOT_ADDR[s], raw, sizeof(raw));
                if (err != 0)
                    return err;
                out.valid[s] = decode(raw, out.rec[s]);
            }
            newest_ = out.newest();
            seq_ = newest_ >= 0 ? out.rec[newest_].seq : 0;
            return 0;
        }

        /**
         * Write @p rec as the next record: seq becomes one after the current record, the other slot is written and
         * read back. On success the written slot becomes current. Call scan() once before the first save().
         */
        int save(OdoRecord &rec)
        {
            const int slot = nextSlot(newest_);
            rec.seq = seq_ + 1;
            uint8_t raw[RECORD_SIZE];
            encode(rec, raw);
            int err = chip_.write(SLOT_ADDR[slot], raw, sizeof(raw));
            if (err != 0)
                return err;
            uint8_t back[RECORD_SIZE];
            err = chip_.read(SLOT_ADDR[slot], back, sizeof(back));
            if (err != 0)
                return err;
            if (std::memcmp(raw, back, sizeof(raw)) != 0)
                return ERR_VERIFY;
            newest_ = slot;
            seq_ = rec.seq;
            return 0;
        }

        /** Overwrite both slots with zeros (no valid record afterwards). */
        int erase()
        {
            uint8_t zeros[RECORD_SIZE * 2] = {};
            const int err = chip_.write(SLOT_ADDR[0], zeros, sizeof(zeros));
            if (err == 0)
            {
                newest_ = -1;
                seq_ = 0;
            }
            return err;
        }

    private:
        Chip &chip_;
        int newest_ = -1;
        uint32_t seq_ = 0;
    };
}
