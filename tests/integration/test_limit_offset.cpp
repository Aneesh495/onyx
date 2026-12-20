#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"

ONYX_TEST(SqlOffsetSkipsLeadingRows) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv(
        "offset_rows",
        "id\n1\n2\n3\n4\n5\n");
    engine.catalog().register_table(tbl);

    auto limited = engine.execute_query("SELECT id FROM offset_rows LIMIT 2 OFFSET 1;");
    ONYX_ASSERT(limited.status.is_ok());
    ONYX_ASSERT(limited.table != nullptr);
    ONYX_ASSERT_EQ(limited.table->num_rows(), 2);
    ONYX_ASSERT_EQ(limited.table->batch(0)->column(0)->get_scalar(0).as_double(), 2.0);
    ONYX_ASSERT_EQ(limited.table->batch(0)->column(0)->get_scalar(1).as_double(), 3.0);

    auto offset_only = engine.execute_query("SELECT id FROM offset_rows OFFSET 3;");
    ONYX_ASSERT(offset_only.status.is_ok());
    ONYX_ASSERT_EQ(offset_only.table->num_rows(), 2);
    ONYX_ASSERT_EQ(offset_only.table->batch(0)->column(0)->get_scalar(0).as_double(), 4.0);

    auto past_end = engine.execute_query("SELECT id FROM offset_rows LIMIT 2 OFFSET 10;");
    ONYX_ASSERT(past_end.status.is_ok());
    ONYX_ASSERT_EQ(past_end.table ? past_end.table->num_rows() : 0, 0);
}
