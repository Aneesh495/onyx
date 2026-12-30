#include "onyx/common/date_utils.hpp"
#include <chrono>
#include <ctime>
#include <stdexcept>

namespace onyx::common {

namespace {
int decimal(std::string_view part) {
    int value = 0;
    for (char ch : part) {
        if (ch < '0' || ch > '9') throw std::invalid_argument("invalid ISO decimal field");
        value = value * 10 + (ch - '0');
    }
    return value;
}
} // namespace

int32_t DateUtils::parse_date(std::string_view date_str) {
    if (date_str.size() != 10 || date_str[4] != '-' || date_str[7] != '-')
        throw std::invalid_argument("expected YYYY-MM-DD");
    const int year = decimal(date_str.substr(0, 4));
    const auto date = std::chrono::year{year} /
        std::chrono::month{static_cast<unsigned>(decimal(date_str.substr(5, 2)))} /
        std::chrono::day{static_cast<unsigned>(decimal(date_str.substr(8, 2)))};
    if (year == 0 || !date.ok()) throw std::invalid_argument("invalid Gregorian date");
    return static_cast<int32_t>(std::chrono::sys_days{date}.time_since_epoch().count());
}

std::string DateUtils::format_date(int32_t epoch_days) {
    std::time_t t = static_cast<std::time_t>(epoch_days) * 86400;
    std::tm* tm = std::gmtime(&t);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%d", tm);
    return std::string(buf);
}

int64_t DateUtils::parse_timestamp(std::string_view ts_str) {
    // The supported seconds-resolution forms are UTC without offset or with Z.
    if ((ts_str.size() != 19 && (ts_str.size() != 20 || ts_str.back() != 'Z')) ||
        (ts_str[10] != 'T' && ts_str[10] != ' ') || ts_str[13] != ':' || ts_str[16] != ':')
        throw std::invalid_argument("expected YYYY-MM-DDTHH:MM:SS[Z]");
    const int64_t days = parse_date(ts_str.substr(0, 10));
    const int hour = decimal(ts_str.substr(11, 2));
    const int minute = decimal(ts_str.substr(14, 2));
    const int second = decimal(ts_str.substr(17, 2));
    if (hour > 23 || minute > 59 || second > 59)
        throw std::invalid_argument("invalid UTC time of day");
    return (days * 86400 + hour * 3600 + minute * 60 + second) * 1000000LL;
}

std::string DateUtils::format_timestamp(int64_t epoch_micros) {
    const auto whole_seconds =
        std::chrono::floor<std::chrono::seconds>(std::chrono::microseconds{epoch_micros});
    std::time_t sec = static_cast<std::time_t>(whole_seconds.count());
    std::tm* tm = std::gmtime(&sec);
    char buf[64];
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", tm);
    return std::string(buf);
}

} // namespace onyx::common
