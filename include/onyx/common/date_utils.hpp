#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace onyx::common {

class DateUtils {
public:
    // Parse Gregorian YYYY-MM-DD (0001–9999) into epoch days; invalid input throws std::invalid_argument.
    static int32_t parse_date(std::string_view date_str);

    // Format epoch days into ISO-8601 date string (YYYY-MM-DD)
    static std::string format_date(int32_t epoch_days);

    // Parse UTC YYYY-MM-DDTHH:MM:SS with optional Z (space separator also accepted).
    // Fractions, offsets and invalid calendar/time fields throw std::invalid_argument.
    static int64_t parse_timestamp(std::string_view ts_str);

    // Format microseconds since epoch into ISO-8601 timestamp string
    static std::string format_timestamp(int64_t epoch_micros);
};

} // namespace onyx::common
