#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"
#include <string>

ONYX_TEST(SqlGroupByOrdinalUsesSelectExpression) {
    auto& engine = onyx::execution::QueryEngine::instance();
    engine.catalog().register_table(onyx::storage::Table::from_csv(
        "group_ordinal_cities",
        "name,city\nalice,nyc\nbob,sf\ncarol,nyc\n"));

    auto grouped = engine.execute_query(
        "SELECT city, COUNT(*) FROM group_ordinal_cities GROUP BY 1 ORDER BY 2 DESC;");
    ONYX_ASSERT(grouped.status.is_ok());
    ONYX_ASSERT(grouped.table != nullptr);
    ONYX_ASSERT_EQ(grouped.table->num_rows(), 2u);
    ONYX_ASSERT(std::string(grouped.table->batch(0)->column(0)->get_string(0)) == "nyc");
    ONYX_ASSERT_EQ(grouped.table->batch(0)->column(1)->get_scalar(0).as_double(), 2.0);

    auto expr = engine.execute_query(
        "SELECT UPPER(city), COUNT(*) FROM group_ordinal_cities GROUP BY 1 ORDER BY 1;");
    ONYX_ASSERT(expr.status.is_ok());
    ONYX_ASSERT_EQ(expr.table->num_rows(), 2u);
    ONYX_ASSERT(std::string(expr.table->batch(0)->column(0)->get_string(0)) == "NYC");
    ONYX_ASSERT(std::string(expr.table->batch(0)->column(0)->get_string(1)) == "SF");

    auto missing = engine.execute_query(
        "SELECT city, COUNT(*) FROM group_ordinal_cities GROUP BY 3;");
    ONYX_ASSERT(!missing.status.is_ok());
}
