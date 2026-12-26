#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"
#include <string>

ONYX_TEST(SqlTrimRemovesSurroundingSpaces) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv(
        "trim_people",
        "id,name\n1,alice\n2,bob\n");
    engine.catalog().register_table(tbl);

    auto trimmed = engine.execute_query("SELECT TRIM('  alice  ') FROM trim_people;");
    ONYX_ASSERT(trimmed.status.is_ok());
    ONYX_ASSERT(std::string(trimmed.table->batch(0)->column(0)->get_string(0)) == "alice");

    auto left = engine.execute_query("SELECT LTRIM('  alice  ') FROM trim_people;");
    ONYX_ASSERT(left.status.is_ok());
    ONYX_ASSERT(std::string(left.table->batch(0)->column(0)->get_string(0)) == "alice  ");

    auto right = engine.execute_query("SELECT RTRIM('  alice  ') FROM trim_people;");
    ONYX_ASSERT(right.status.is_ok());
    ONYX_ASSERT(std::string(right.table->batch(0)->column(0)->get_string(0)) == "  alice");
}
