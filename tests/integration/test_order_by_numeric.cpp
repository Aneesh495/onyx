#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"
#include <cmath>

ONYX_TEST(SqlOrderBySortsFloatingPointColumns) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv(
        "order_rows",
        "id,latency\n"
        "1,50.5\n"
        "2,1200.0\n"
        "3,8.25\n"
        "4,1500.0\n"
        "5,800.0\n");
    engine.catalog().register_table(tbl);

    auto desc = engine.execute_query("SELECT latency FROM order_rows ORDER BY latency DESC;");
    ONYX_ASSERT(desc.status.is_ok());
    ONYX_ASSERT(desc.table != nullptr);
    ONYX_ASSERT_EQ(desc.table->num_rows(), 5);
    ONYX_ASSERT(std::abs(desc.table->batch(0)->column(0)->get_scalar(0).as_double() - 1500.0) < 1e-9);
    ONYX_ASSERT(std::abs(desc.table->batch(0)->column(0)->get_scalar(4).as_double() - 8.25) < 1e-9);

    auto asc = engine.execute_query("SELECT id FROM order_rows ORDER BY latency ASC LIMIT 2;");
    ONYX_ASSERT(asc.status.is_ok());
    ONYX_ASSERT_EQ(asc.table->batch(0)->column(0)->get_scalar(0).as_double(), 3.0);
    ONYX_ASSERT_EQ(asc.table->batch(0)->column(0)->get_scalar(1).as_double(), 1.0);
}
