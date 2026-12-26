#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"

ONYX_TEST(SqlIsNullFiltersMissingValues) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv(
        "is_null_rows",
        "status,latency\n1,10\n,100\n1,30\n,300\n2,20\n");
    engine.catalog().register_table(tbl);

    auto missing = engine.execute_query("SELECT status FROM is_null_rows WHERE status IS NULL;");
    ONYX_ASSERT(missing.status.is_ok());
    ONYX_ASSERT(missing.table != nullptr);
    ONYX_ASSERT_EQ(missing.table->num_rows(), 2u);

    auto present = engine.execute_query("SELECT status FROM is_null_rows WHERE status IS NOT NULL;");
    ONYX_ASSERT(present.status.is_ok());
    ONYX_ASSERT_EQ(present.table->num_rows(), 3u);
}
