#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"
#include <cmath>

ONYX_TEST(SqlAggregateInsideExpression) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv("agg_people", "id\n1\n2\n3\n");
    engine.catalog().register_table(tbl);
    auto result = engine.execute_query("SELECT COUNT(*) + 1 FROM agg_people;");
    ONYX_ASSERT(result.status.is_ok());
    ONYX_ASSERT(result.table->batch(0)->num_rows() == 1);
    ONYX_ASSERT(std::abs(result.table->batch(0)->column(0)->get_scalar(0).as_double() - 4.0) < 1e-9);
}
