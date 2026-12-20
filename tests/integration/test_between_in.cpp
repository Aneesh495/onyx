#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"

ONYX_TEST(SqlBetweenAndInPredicatesFilterRows) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv(
        "between_in_rows",
        "latency,status\n50,1\n150,2\n300,1\n700,2\n");
    engine.catalog().register_table(tbl);

    auto between = engine.execute_query("SELECT COUNT(*) FROM between_in_rows WHERE latency BETWEEN 100 AND 500;");
    ONYX_ASSERT(between.status.is_ok());
    ONYX_ASSERT_EQ(between.table->batch(0)->column(0)->get_scalar(0).as_double(), 2.0);

    auto not_between = engine.execute_query("SELECT COUNT(*) FROM between_in_rows WHERE latency NOT BETWEEN 100 AND 500;");
    ONYX_ASSERT(not_between.status.is_ok());
    ONYX_ASSERT_EQ(not_between.table->batch(0)->column(0)->get_scalar(0).as_double(), 2.0);

    auto in_one = engine.execute_query("SELECT COUNT(*) FROM between_in_rows WHERE status IN (2);");
    ONYX_ASSERT(in_one.status.is_ok());
    ONYX_ASSERT_EQ(in_one.table->batch(0)->column(0)->get_scalar(0).as_double(), 2.0);

    auto not_in = engine.execute_query("SELECT COUNT(*) FROM between_in_rows WHERE status NOT IN (1);");
    ONYX_ASSERT(not_in.status.is_ok());
    ONYX_ASSERT_EQ(not_in.table->batch(0)->column(0)->get_scalar(0).as_double(), 2.0);

    auto missing = engine.execute_query("SELECT COUNT(*) FROM between_in_rows WHERE status IN (3);");
    ONYX_ASSERT(missing.status.is_ok());
    ONYX_ASSERT_EQ(missing.table->batch(0)->column(0)->get_scalar(0).as_double(), 0.0);
}
