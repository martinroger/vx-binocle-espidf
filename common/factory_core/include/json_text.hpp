/**
 * @file json_text.hpp
 * @brief A text of fixed size, filled piece by piece. Used to build the JSON replies without the heap.
 *
 * Plain C++ with no ESP-IDF include, so it runs in host tests.
 */

#pragma once

#include <cstdarg>
#include <cstddef>
#include <cstdio>

namespace vx::factory
{
    /**
     * @brief Text buffer that never overflows and remembers when something did not fit.
     * @tparam CAPACITY_BYTES Size of the buffer, including the final zero
     * @note Thread safety: none. One task owns each object.
     */
    template <std::size_t CAPACITY_BYTES>
    class JsonText
    {
    public:
        /**
         * @brief Adds formatted text at the end.
         * @param[in] format printf format, followed by its arguments
         * @note Side effects: text that does not fit is dropped, and isComplete() then stays false until clear().
         */
        __attribute__((format(printf, 2, 3))) void append(const char *format, ...)
        {
            if (!isEverythingAdded)
                return;
            va_list arguments;
            va_start(arguments, format);
            const int neededBytes = std::vsnprintf(buffer + usedBytes, CAPACITY_BYTES - usedBytes, format, arguments);
            va_end(arguments);
            if (neededBytes < 0 || static_cast<std::size_t>(neededBytes) >= CAPACITY_BYTES - usedBytes)
            {
                buffer[usedBytes] = '\0';
                isEverythingAdded = false;
                return;
            }
            usedBytes += static_cast<std::size_t>(neededBytes);
        }

        /** @brief Empties the text. */
        void clear()
        {
            buffer[0] = '\0';
            usedBytes = 0;
            isEverythingAdded = true;
        }

        /** @return true when every append() fitted. The text must not be sent otherwise. */
        bool isComplete() const { return isEverythingAdded; }

        /** @return The text, always ended by a zero */
        const char *text() const { return buffer; }

    private:
        char buffer[CAPACITY_BYTES] = {};
        std::size_t usedBytes = 0;
        bool isEverythingAdded = true;
    };
}
