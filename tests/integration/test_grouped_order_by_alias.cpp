#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"

ONYX_TEST(SqlGroupedOrderByUsesSelectAlias) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv("alias_cities", "name,city\nalice,nyc\nbob,sf\ncarol,nyc\n");
    engine.catalog().register_table(tbl);

    auto ascending = engine.execute_query("SELECT city, COUNT(*) AS n FROM alias_cities GROUP BY city ORDER BY n ASC;");
    ONYX_ASSERT(ascending.status.is_ok());
    ONYX_ASSERT(ascending.table->batch(0)->num_rows() == 2);
    ONYX_ASSERT(std::string(ascending.table->batch(0)->column(0)->get_string(0)) == "sf");
    ONYX_ASSERT(ascending.table->batch(0)->column(1)->get_scalar(0).as_double() == 1.0);

    auto descending = engine.execute_query("SELECT city, COUNT(*) AS n FROM alias_cities GROUP BY city ORDER BY n DESC;");
    ONYX_ASSERT(descending.status.is_ok());
    ONYX_ASSERT(std::string(descending.table->batch(0)->column(0)->get_string(0)) == "nyc");
    ONYX_ASSERT(descending.table->batch(0)->column(1)->get_scalar(0).as_double() == 2.0);
}
