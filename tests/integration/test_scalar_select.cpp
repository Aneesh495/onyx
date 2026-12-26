#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"

ONYX_TEST(ScalarSelectExpressionsAreEvaluated) {
    auto& engine = onyx::execution::QueryEngine::instance();
    engine.catalog().register_table(onyx::storage::Table::from_csv(
        "scalar_rows",
        "id,name,latency\n1,alice,10\n2,bob,20\n"));

    auto plus = engine.execute_query("SELECT latency + 1 FROM scalar_rows;");
    ONYX_ASSERT(plus.status.is_ok());
    ONYX_ASSERT(plus.table != nullptr);
    ONYX_ASSERT_EQ(plus.table->num_rows(), 2u);
    ONYX_ASSERT_EQ(plus.table->batch(0)->column(0)->get_scalar(0).as_double(), 11.0);
    ONYX_ASSERT_EQ(plus.table->batch(0)->column(0)->get_scalar(1).as_double(), 21.0);

    auto upper = engine.execute_query("SELECT UPPER(name) FROM scalar_rows;");
    ONYX_ASSERT(upper.status.is_ok());
    ONYX_ASSERT_EQ(upper.table->num_rows(), 2u);
    ONYX_ASSERT_EQ(upper.table->batch(0)->column(0)->get_scalar(0).to_string(), std::string("ALICE"));

    auto length = engine.execute_query("SELECT LENGTH(name) FROM scalar_rows;");
    ONYX_ASSERT(length.status.is_ok());
    ONYX_ASSERT_EQ(length.table->batch(0)->column(0)->get_scalar(1).as_double(), 3.0);
}
