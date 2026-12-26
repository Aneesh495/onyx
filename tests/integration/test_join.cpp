#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"

ONYX_TEST(SqlJoinReturnsMatchingRows) {
    auto& engine = onyx::execution::QueryEngine::instance();
    engine.catalog().register_table(onyx::storage::Table::from_csv(
        "join_people",
        "id,status\n1,1\n2,2\n3,1\n4,2\n5,1\n"));
    engine.catalog().register_table(onyx::storage::Table::from_csv(
        "join_labels",
        "status,code\n1,10\n"));

    auto inner = engine.execute_query(
        "SELECT join_people.id, join_labels.code FROM join_people JOIN join_labels ON join_people.status = join_labels.status;");
    ONYX_ASSERT(inner.status.is_ok());
    ONYX_ASSERT(inner.table != nullptr);
    ONYX_ASSERT_EQ(inner.table->num_rows(), 3u);

    auto left = engine.execute_query(
        "SELECT join_people.id, join_labels.code FROM join_people LEFT JOIN join_labels ON join_people.status = join_labels.status;");
    ONYX_ASSERT(left.status.is_ok());
    ONYX_ASSERT(left.table != nullptr);
    ONYX_ASSERT_EQ(left.table->num_rows(), 5u);
    auto batch = left.table->batch(0);
    ONYX_ASSERT(batch != nullptr);
    ONYX_ASSERT(batch->column(1)->get_scalar(1).is_null());
}
