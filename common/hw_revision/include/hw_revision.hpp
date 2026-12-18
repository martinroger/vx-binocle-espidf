/**
 * @file hw_revision.hpp
 * @brief Compile-time view of the interface board hardware revision chosen in Kconfig.
 *
 * The revision is picked at build time (menuconfig "VX Binocle hardware revision", or one of the
 * sdkconfig.defaults.<rev> profiles used by the CMake presets and CI). Code branches on these constants with
 * `if constexpr`, so features a board lacks compile out.
 */

#pragma once

#include <cstdint>

#include "sdkconfig.h"

namespace vx::hw
{
    /** Interface board revisions. The value is the minor version (v0.x), 2 for anything before v0.3. */
    enum class Revision : uint8_t
    {
        PreV0_3 = 2,
        V0_3 = 3,
        V0_4 = 4,
    };

    /** Revision this image was built for. */
    inline constexpr Revision REVISION = static_cast<Revision>(CONFIG_HW_REV_NUMBER);
    static_assert(CONFIG_HW_REV_NUMBER >= 2 && CONFIG_HW_REV_NUMBER <= 4, "unknown CONFIG_HW_REV_NUMBER");

    /** Human-readable revision, for logs and the factory app. */
    inline constexpr const char *REVISION_NAME = CONFIG_HW_REV_NAME;

    /** @return true when this image targets @p rev or a later revision. */
    constexpr bool isAtLeast(Revision rev)
    {
        return static_cast<uint8_t>(REVISION) >= static_cast<uint8_t>(rev);
    }

#if CONFIG_HW_HAS_FRAM
    /** True when the board carries the I2C FRAM (v0.4 and later). */
    inline constexpr bool HAS_FRAM = true;
    /** 7-bit base I2C address of the FRAM. The FM24CL16B answers on FRAM_I2C_ADDRESS + page (0..7). */
    inline constexpr uint8_t FRAM_I2C_ADDRESS = CONFIG_FRAM_I2C_ADDRESS;
    /** FRAM capacity in bytes (2048 for the FM24CL16B). */
    inline constexpr uint32_t FRAM_SIZE_BYTES = CONFIG_FRAM_SIZE_BYTES;
#else
    inline constexpr bool HAS_FRAM = false;
    inline constexpr uint8_t FRAM_I2C_ADDRESS = 0;
    inline constexpr uint32_t FRAM_SIZE_BYTES = 0;
#endif
}
