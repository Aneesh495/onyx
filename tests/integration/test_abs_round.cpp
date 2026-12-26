#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"
#include <cmath>

ONYX_TEST(SqlAbsAndRoundEvaluate) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv(
        "abs_people",
        "id,latency\n1,10\n2,20\n3,30\n4,40\n5,50\n");
    engine.catalog().register_table(tbl);

    auto abs_result = engine.execute_query("SELECT ABS(latency - 30) FROM abs_people;");
    ONYX_ASSERT(abs_result.status.is_ok());
    ONYX_ASSERT(std::abs(abs_result.table->batch(0)->column(0)->get_scalar(0).as_double() - 20.0) < 1e-9);
    ONYX_ASSERT(std::abs(abs_result.table->batch(0)->column(0)->get_scalar(2).as_double() - 0.0) < 1e-9);
    ONYX_ASSERT(!abs_result.table->batch(0)->column(0)->get_scalar(0).is_null());

    auto round_result = engine.execute_query("SELECT ROUND(latency / 3) FROM abs_people;");
    ONYX_ASSERT(round_result.status.is_ok());
    ONYX_ASSERT(std::abs(round_result.table->batch(0)->column(0)->get_scalar(0).as_double() - 3.0) < 1e-9);
    ONYX_ASSERT(std::abs(round_result.table->batch(0)->column(0)->get_scalar(1).as_double() - 7.0) < 1e-9);
}
