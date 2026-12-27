#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"
#include <string>

ONYX_TEST(SqlGroupBySelectAliasGroupsByAliasedExpression) {
    auto& engine = onyx::execution::QueryEngine::instance();
    engine.catalog().register_table(onyx::storage::Table::from_csv(
        "group_alias_cities",
        "name,city\nalice,nyc\nbob,sf\ncarol,nyc\n"));

    auto alias = engine.execute_query(
        "SELECT city AS c, COUNT(*) FROM group_alias_cities GROUP BY c ORDER BY c;");
    ONYX_ASSERT(alias.status.is_ok());
    ONYX_ASSERT(alias.table != nullptr);
    ONYX_ASSERT_EQ(alias.table->num_rows(), 2u);
    ONYX_ASSERT(std::string(alias.table->batch(0)->column(0)->get_string(0)) == "nyc");
    ONYX_ASSERT_EQ(alias.table->batch(0)->column(1)->get_scalar(0).as_double(), 2.0);

    auto expr = engine.execute_query(
        "SELECT UPPER(city) AS u, COUNT(*) FROM group_alias_cities GROUP BY u ORDER BY u;");
    ONYX_ASSERT(expr.status.is_ok());
    ONYX_ASSERT_EQ(expr.table->num_rows(), 2u);
    ONYX_ASSERT(std::string(expr.table->batch(0)->column(0)->get_string(0)) == "NYC");
    ONYX_ASSERT(std::string(expr.table->batch(0)->column(0)->get_string(1)) == "SF");
}
