#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"

ONYX_TEST(SqlHavingUsesSelectAlias) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto cities = onyx::storage::Table::from_csv("having_alias_cities", "name,city\nalice,nyc\nbob,sf\ncarol,nyc\n");
    engine.catalog().register_table(cities);

    auto filtered = engine.execute_query(
        "SELECT city, COUNT(*) AS n FROM having_alias_cities GROUP BY city HAVING n > 1;");
    ONYX_ASSERT(filtered.status.is_ok());
    ONYX_ASSERT(filtered.table->batch(0)->num_rows() == 1);
    ONYX_ASSERT(std::string(filtered.table->batch(0)->column(0)->get_string(0)) == "nyc");
    ONYX_ASSERT(filtered.table->batch(0)->column(1)->get_scalar(0).as_double() == 2.0);

    auto group_alias = engine.execute_query(
        "SELECT city AS c, COUNT(*) AS n FROM having_alias_cities GROUP BY city HAVING c = 'sf';");
    ONYX_ASSERT(group_alias.status.is_ok());
    ONYX_ASSERT(group_alias.table->batch(0)->num_rows() == 1);
    ONYX_ASSERT(std::string(group_alias.table->batch(0)->column(0)->get_string(0)) == "sf");
}
