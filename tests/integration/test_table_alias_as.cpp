#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"

ONYX_TEST(SqlTableAliasAcceptsAs) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto cities = onyx::storage::Table::from_csv("as_alias_cities", "name,city\nalice,nyc\nbob,sf\ncarol,nyc\n");
    auto people = onyx::storage::Table::from_csv("as_alias_people", "id,name\n1,alice\n2,bob\n3,carol\n");
    engine.catalog().register_table(cities);
    engine.catalog().register_table(people);

    auto single = engine.execute_query("SELECT name FROM as_alias_cities AS c;");
    ONYX_ASSERT(single.status.is_ok());
    ONYX_ASSERT(single.table->batch(0)->num_rows() == 3);

    auto joined = engine.execute_query(
        "SELECT c.name, p.id FROM as_alias_cities AS c JOIN as_alias_people AS p ON c.name = p.name WHERE c.city = 'sf';");
    ONYX_ASSERT(joined.status.is_ok());
    ONYX_ASSERT(joined.table->batch(0)->num_rows() == 1);
    ONYX_ASSERT(std::string(joined.table->batch(0)->column(0)->get_string(0)) == "bob");
    ONYX_ASSERT(joined.table->batch(0)->column(1)->get_scalar(0).as_double() == 2.0);
}
