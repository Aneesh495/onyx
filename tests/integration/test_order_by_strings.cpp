#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"

ONYX_TEST(OrderBySortsStringColumns) {
    auto& engine = onyx::execution::QueryEngine::instance();
    engine.catalog().register_table(onyx::storage::Table::from_csv(
        "order_string_rows",
        "id,name\n1,erin\n2,dave\n3,carol\n4,bob\n5,alice\n"));
    auto sorted = engine.execute_query("SELECT name FROM order_string_rows ORDER BY name;");
    ONYX_ASSERT(sorted.status.is_ok());
    ONYX_ASSERT(sorted.table != nullptr);
    ONYX_ASSERT_EQ(sorted.table->num_rows(), 5u);
    auto col = sorted.table->batch(0)->column("name");
    ONYX_ASSERT(col != nullptr);
    ONYX_ASSERT_EQ(col->get_scalar(0).to_string(), std::string("alice"));
    ONYX_ASSERT_EQ(col->get_scalar(4).to_string(), std::string("erin"));
}
