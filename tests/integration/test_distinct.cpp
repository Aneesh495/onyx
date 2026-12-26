#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"

ONYX_TEST(SqlDistinctRemovesDuplicateProjectedRows) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv(
        "distinct_rows",
        "status,latency\n1,10\n2,100\n1,30\n2,300\n1,20\n");
    engine.catalog().register_table(tbl);

    auto distinct = engine.execute_query("SELECT DISTINCT status FROM distinct_rows;");
    ONYX_ASSERT(distinct.status.is_ok());
    ONYX_ASSERT(distinct.table != nullptr);
    ONYX_ASSERT_EQ(distinct.table->num_rows(), 2u);

    auto limited = engine.execute_query("SELECT DISTINCT status FROM distinct_rows LIMIT 1;");
    ONYX_ASSERT(limited.status.is_ok());
    ONYX_ASSERT_EQ(limited.table->num_rows(), 1u);
}
