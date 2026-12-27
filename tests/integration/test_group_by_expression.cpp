#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"
#include <string>

ONYX_TEST(SqlGroupByExpressionGroupsComputedKeys) {
    auto& engine = onyx::execution::QueryEngine::instance();
    engine.catalog().register_table(onyx::storage::Table::from_csv(
        "group_expr_cities",
        "name,city\nalice,nyc\nbob,sf\ncarol,nyc\n"));

    auto upper = engine.execute_query(
        "SELECT UPPER(city), COUNT(*) FROM group_expr_cities GROUP BY UPPER(city) ORDER BY 1;");
    ONYX_ASSERT(upper.status.is_ok());
    ONYX_ASSERT(upper.table != nullptr);
    ONYX_ASSERT_EQ(upper.table->num_rows(), 2u);
    ONYX_ASSERT(std::string(upper.table->batch(0)->column(0)->get_string(0)) == "NYC");
    ONYX_ASSERT(std::string(upper.table->batch(0)->column(0)->get_string(1)) == "SF");
    ONYX_ASSERT_EQ(upper.table->batch(0)->column(1)->get_scalar(0).as_double(), 2.0);
    ONYX_ASSERT_EQ(upper.table->batch(0)->column(1)->get_scalar(1).as_double(), 1.0);

    engine.catalog().register_table(onyx::storage::Table::from_csv(
        "group_expr_people",
        "id,name\n1,alice\n2,bob\n3,carol\n"));
    auto plus = engine.execute_query(
        "SELECT id + 1, COUNT(*) FROM group_expr_people GROUP BY id + 1 ORDER BY 1;");
    ONYX_ASSERT(plus.status.is_ok());
    ONYX_ASSERT_EQ(plus.table->num_rows(), 3u);
    ONYX_ASSERT_EQ(plus.table->batch(0)->column(0)->get_scalar(0).as_double(), 2.0);
    ONYX_ASSERT_EQ(plus.table->batch(0)->column(0)->get_scalar(2).as_double(), 4.0);
}
