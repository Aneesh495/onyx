#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"
#include <cmath>

ONYX_TEST(SqlRoundHonorsDecimalPlaces) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv("round_people", "id\n1\n");
    engine.catalog().register_table(tbl);
    auto rounded = engine.execute_query("SELECT ROUND(1.25, 1) FROM round_people;");
    ONYX_ASSERT(rounded.status.is_ok());
    ONYX_ASSERT(std::abs(rounded.table->batch(0)->column(0)->get_scalar(0).as_double() - 1.3) < 1e-9);
    auto whole = engine.execute_query("SELECT ROUND(1.6) FROM round_people;");
    ONYX_ASSERT(whole.status.is_ok());
    ONYX_ASSERT(whole.table->batch(0)->column(0)->get_scalar(0).as_double() == 2.0);
}
