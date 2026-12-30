#include "test_framework.hpp"
#include "onyx/common/date_utils.hpp"

ONYX_TEST(DateUtilsIsoParsingAndFormatting) {
    std::string date_str = "2024-03-15";
    int32_t days = onyx::common::DateUtils::parse_date(date_str);
    ONYX_ASSERT(days > 0);
    std::string formatted = onyx::common::DateUtils::format_date(days);
    ONYX_ASSERT_EQ(formatted, date_str);
}

ONYX_TEST(TimestampUtilsIsoParsingAndFormatting) {
    std::string ts_str = "2024-03-15T10:30:00Z";
    int64_t micros = onyx::common::DateUtils::parse_timestamp(ts_str);
    ONYX_ASSERT(micros > 0);
    std::string formatted = onyx::common::DateUtils::format_timestamp(micros);
    ONYX_ASSERT_EQ(formatted, ts_str);
}

ONYX_TEST(TimestampFormattingFloorsNegativeFractionalSeconds) {
    using onyx::common::DateUtils;
    ONYX_ASSERT_EQ(DateUtils::format_timestamp(-1), std::string("1969-12-31T23:59:59Z"));
    ONYX_ASSERT_EQ(DateUtils::format_timestamp(-1000000), std::string("1969-12-31T23:59:59Z"));
    ONYX_ASSERT_EQ(DateUtils::format_timestamp(-1000001), std::string("1969-12-31T23:59:58Z"));
    ONYX_ASSERT_EQ(DateUtils::format_timestamp(999999), std::string("1970-01-01T00:00:00Z"));
}

ONYX_TEST(DateUtilsRejectsMalformedAndImpossibleCalendarDates) {
    using onyx::common::DateUtils;
    for (const auto* value : {"", "2024-03", "2024/03/15", "2024-3x-15",
                              "2023-02-29", "1900-02-29", "2024-04-31", "2024-00-01",
                              "2024-13-01", "2024-01-00", "2024-01-01junk", "0000-01-01"}) {
        bool rejected = false;
        try { (void)DateUtils::parse_date(value); } catch (const std::invalid_argument&) { rejected = true; }
        ONYX_ASSERT(rejected);
    }
    ONYX_ASSERT_EQ(DateUtils::parse_date("1970-01-01"), 0);
    ONYX_ASSERT_EQ(DateUtils::parse_date("1969-12-31"), -1);
    ONYX_ASSERT_EQ(DateUtils::parse_date("2000-03-01") - DateUtils::parse_date("2000-02-28"), 2);
    ONYX_ASSERT_EQ(DateUtils::parse_date("1900-03-01") - DateUtils::parse_date("1900-02-28"), 1);
    ONYX_ASSERT_EQ(DateUtils::format_date(DateUtils::parse_date("2024-02-29")), std::string("2024-02-29"));
}

ONYX_TEST(DateUtilsRejectsMalformedOrAmbiguousUtcTimestamps) {
    using onyx::common::DateUtils;
    for (const auto* value : {"", "2024-01-01", "2024-01-01X00:00:00", "2024-01-01T00-00-00",
                              "2024-01-01T24:00:00", "2024-01-01T00:60:00", "2024-01-01T00:00:60",
                              "2024-02-30T00:00:00Z", "2024-01-01T00:00:0x", "2024-01-01T00:00:00+01:00",
                              "2024-01-01T00:00:00.25Z", "2024-01-01T00:00:00x"}) {
        bool rejected = false;
        try { (void)DateUtils::parse_timestamp(value); } catch (const std::invalid_argument&) { rejected = true; }
        ONYX_ASSERT(rejected);
    }
    ONYX_ASSERT_EQ(DateUtils::parse_timestamp("1970-01-01T00:00:00Z"), 0LL);
    ONYX_ASSERT_EQ(DateUtils::parse_timestamp("1969-12-31T23:59:59"), -1000000LL);
    ONYX_ASSERT_EQ(DateUtils::parse_timestamp("1970-01-02 01:02:03"), 90123000000LL);
}
