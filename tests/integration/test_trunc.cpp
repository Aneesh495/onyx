#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"
#include <cmath>

ONYX_TEST(SqlTruncDropsFractionalPart) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv("trunc_people", "id\n1\n");
    engine.catalog().register_table(tbl);
    auto whole = engine.execute_query("SELECT TRUNC(1.9) FROM trunc_people;");
    ONYX_ASSERT(whole.status.is_ok());
    ONYX_ASSERT(whole.table->batch(0)->column(0)->get_scalar(0).as_double() == 1.0);
    auto negative = engine.execute_query("SELECT TRUNC(-1.9) FROM trunc_people;");
    ONYX_ASSERT(negative.status.is_ok());
    ONYX_ASSERT(negative.table->batch(0)->column(0)->get_scalar(0).as_double() == -1.0);
    auto digits = engine.execute_query("SELECT TRUNCATE(1.29, 1) FROM trunc_people;");
    ONYX_ASSERT(digits.status.is_ok());
    ONYX_ASSERT(std::abs(digits.table->batch(0)->column(0)->get_scalar(0).as_double() - 1.2) < 1e-9);
}
