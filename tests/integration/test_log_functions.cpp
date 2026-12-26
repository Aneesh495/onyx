#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"
#include <cmath>

ONYX_TEST(SqlLog10AndLog2Evaluate) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv("log_people", "id\n1\n");
    engine.catalog().register_table(tbl);
    auto log10 = engine.execute_query("SELECT LOG10(100) FROM log_people;");
    ONYX_ASSERT(log10.status.is_ok());
    ONYX_ASSERT(std::abs(log10.table->batch(0)->column(0)->get_scalar(0).as_double() - 2.0) < 1e-9);
    auto log2 = engine.execute_query("SELECT LOG2(8) FROM log_people;");
    ONYX_ASSERT(log2.status.is_ok());
    ONYX_ASSERT(std::abs(log2.table->batch(0)->column(0)->get_scalar(0).as_double() - 3.0) < 1e-9);
}
