#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"

ONYX_TEST(SqlConcatOperatorJoinsStrings) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv("concat_people", "id\n1\n");
    engine.catalog().register_table(tbl);
    auto joined = engine.execute_query("SELECT 'a' || 'b' FROM concat_people;");
    ONYX_ASSERT(joined.status.is_ok());
    ONYX_ASSERT(joined.table->schema()->field(0).type.id == onyx::TypeId::STRING);
    ONYX_ASSERT(joined.table->batch(0)->column(0)->get_scalar(0).get<std::string>() == "ab");
    auto missing = engine.execute_query("SELECT 'a' || NULL FROM concat_people;");
    ONYX_ASSERT(missing.status.is_ok());
    ONYX_ASSERT(missing.table->batch(0)->column(0)->get_scalar(0).is_null());

    auto cities = onyx::storage::Table::from_csv("concat_cities", "name,city\nalice,nyc\nbob,sf\ncarol,nyc\n");
    engine.catalog().register_table(cities);
    auto filtered = engine.execute_query("SELECT name FROM concat_cities WHERE name || city = 'alicenyc';");
    ONYX_ASSERT(filtered.status.is_ok());
    ONYX_ASSERT(filtered.table->batch(0)->num_rows() == 1);
    ONYX_ASSERT(std::string(filtered.table->batch(0)->column(0)->get_string(0)) == "alice");
    auto none = engine.execute_query("SELECT name FROM concat_cities WHERE name || city = 'nobody';");
    ONYX_ASSERT(none.status.is_ok());
    ONYX_ASSERT(!none.table || none.table->num_rows() == 0);
}
