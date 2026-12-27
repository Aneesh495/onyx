#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"

ONYX_TEST(SqlGroupedStringExpressionsKeepText) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto cities = onyx::storage::Table::from_csv("grouped_string_cities", "name,city\nalice,nyc\nbob,sf\ncarol,nyc\n");
    engine.catalog().register_table(cities);

    auto upper = engine.execute_query(
        "SELECT UPPER(city), COUNT(*) FROM grouped_string_cities GROUP BY city ORDER BY city ASC;");
    ONYX_ASSERT(upper.status.is_ok());
    ONYX_ASSERT(upper.table->schema()->field(0).type.id == onyx::TypeId::STRING);
    ONYX_ASSERT(std::string(upper.table->batch(0)->column(0)->get_string(0)) == "NYC");
    ONYX_ASSERT(std::string(upper.table->batch(0)->column(0)->get_string(1)) == "SF");

    auto joined = engine.execute_query(
        "SELECT city || '!', COUNT(*) FROM grouped_string_cities GROUP BY city ORDER BY city ASC;");
    ONYX_ASSERT(joined.status.is_ok());
    ONYX_ASSERT(joined.table->schema()->field(0).type.id == onyx::TypeId::STRING);
    ONYX_ASSERT(std::string(joined.table->batch(0)->column(0)->get_string(0)) == "nyc!");
    ONYX_ASSERT(std::string(joined.table->batch(0)->column(0)->get_string(1)) == "sf!");
}
