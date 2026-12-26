#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"

ONYX_TEST(SqlOrderByAggregateCount) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv(
        "order_agg_people",
        "id,status\n1,1\n2,2\n3,1\n4,2\n5,1\n");
    engine.catalog().register_table(tbl);

    auto ordered = engine.execute_query("SELECT status, COUNT(*) FROM order_agg_people GROUP BY status ORDER BY COUNT(*) ASC;");
    ONYX_ASSERT(ordered.status.is_ok());
    ONYX_ASSERT(ordered.table->batch(0)->num_rows() == 2);
    ONYX_ASSERT(ordered.table->batch(0)->column(1)->get_scalar(0).as_double() == 2.0);
    ONYX_ASSERT(ordered.table->batch(0)->column(1)->get_scalar(1).as_double() == 3.0);
}
