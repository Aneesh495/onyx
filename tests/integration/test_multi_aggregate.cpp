#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"
#include <cmath>

ONYX_TEST(SqlMultipleAggregatesFillEveryColumn) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv(
        "multi_scores",
        "score\n10.5\n25.0\n5.5\n40.0\n15.0\n");
    engine.catalog().register_table(tbl);

    auto res = engine.execute_query("SELECT COUNT(*), SUM(score), AVG(score) FROM multi_scores;");
    ONYX_ASSERT(res.status.is_ok());
    ONYX_ASSERT(res.table != nullptr);
    auto batch = res.table->batch(0);
    ONYX_ASSERT(!batch->column(0)->get_scalar(0).is_null());
    ONYX_ASSERT(!batch->column(1)->get_scalar(0).is_null());
    ONYX_ASSERT(!batch->column(2)->get_scalar(0).is_null());
    ONYX_ASSERT_EQ(batch->column(0)->get_scalar(0).as_double(), 5.0);
    ONYX_ASSERT(std::abs(batch->column(1)->get_scalar(0).as_double() - 96.0) < 1e-9);
    ONYX_ASSERT(std::abs(batch->column(2)->get_scalar(0).as_double() - 19.2) < 1e-9);
}
