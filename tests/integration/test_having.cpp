#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"

ONYX_TEST(SqlHavingFiltersGroupedAggregates) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv(
        "having_rows",
        "status,latency\n1,10\n2,100\n1,30\n2,300\n1,20\n");
    engine.catalog().register_table(tbl);

    auto counted = engine.execute_query(
        "SELECT status, COUNT(*) FROM having_rows GROUP BY status HAVING COUNT(*) > 2;");
    ONYX_ASSERT(counted.status.is_ok());
    ONYX_ASSERT(counted.table != nullptr);
    ONYX_ASSERT_EQ(counted.table->num_rows(), 1u);
    ONYX_ASSERT_EQ(counted.table->batch(0)->column(0)->get_scalar(0).as_double(), 1.0);
    ONYX_ASSERT_EQ(counted.table->batch(0)->column(1)->get_scalar(0).as_double(), 3.0);

    auto summed = engine.execute_query(
        "SELECT status, SUM(latency) FROM having_rows GROUP BY status HAVING SUM(latency) > 100;");
    ONYX_ASSERT(summed.status.is_ok());
    ONYX_ASSERT_EQ(summed.table->num_rows(), 1u);
    ONYX_ASSERT_EQ(summed.table->batch(0)->column(0)->get_scalar(0).as_double(), 2.0);
    ONYX_ASSERT_EQ(summed.table->batch(0)->column(1)->get_scalar(0).as_double(), 400.0);
}
