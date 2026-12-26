#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"

ONYX_TEST(SqlCountDistinctCountsUniqueValues) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv(
        "count_distinct_people",
        "id,status\n1,1\n2,2\n3,1\n4,3\n");
    engine.catalog().register_table(tbl);
    auto result = engine.execute_query("SELECT COUNT(DISTINCT status) FROM count_distinct_people;");
    ONYX_ASSERT(result.status.is_ok());
    ONYX_ASSERT(result.table->batch(0)->column(0)->get_scalar(0).as_double() == 3.0);
    auto grouped = engine.execute_query(
        "SELECT status, COUNT(DISTINCT id) FROM count_distinct_people GROUP BY status;");
    ONYX_ASSERT(grouped.status.is_ok());
    ONYX_ASSERT(grouped.table->batch(0)->num_rows() == 3);
}
