#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"
#include <cmath>

ONYX_TEST(SqlCbrtEvaluatesCubeRoot) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv("cbrt_people", "id\n1\n");
    engine.catalog().register_table(tbl);
    auto cbrt = engine.execute_query("SELECT CBRT(8) FROM cbrt_people;");
    ONYX_ASSERT(cbrt.status.is_ok());
    ONYX_ASSERT(std::abs(cbrt.table->batch(0)->column(0)->get_scalar(0).as_double() - 2.0) < 1e-9);
    auto negative = engine.execute_query("SELECT CBRT(-8) FROM cbrt_people;");
    ONYX_ASSERT(negative.status.is_ok());
    ONYX_ASSERT(std::abs(negative.table->batch(0)->column(0)->get_scalar(0).as_double() + 2.0) < 1e-9);
}
