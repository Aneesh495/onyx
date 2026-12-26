#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"
#include <string>

ONYX_TEST(SqlSubstrReturnsTextSlice) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv(
        "substr_people",
        "id,name\n1,alice\n2,bob\n");
    engine.catalog().register_table(tbl);

    auto sliced = engine.execute_query("SELECT SUBSTR(name, 1, 2) FROM substr_people;");
    ONYX_ASSERT(sliced.status.is_ok());
    ONYX_ASSERT(std::string(sliced.table->batch(0)->column(0)->get_string(0)) == "al");
    ONYX_ASSERT(std::string(sliced.table->batch(0)->column(0)->get_string(1)) == "bo");

    auto tail = engine.execute_query("SELECT SUBSTRING(name, 2) FROM substr_people;");
    ONYX_ASSERT(tail.status.is_ok());
    ONYX_ASSERT(std::string(tail.table->batch(0)->column(0)->get_string(0)) == "lice");
    ONYX_ASSERT(std::string(tail.table->batch(0)->column(0)->get_string(1)) == "ob");
}
