#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"

ONYX_TEST(SqlJoinUsesTableAlias) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto cities = onyx::storage::Table::from_csv("alias_join_cities", "name,city\nalice,nyc\nbob,sf\ncarol,nyc\n");
    auto people = onyx::storage::Table::from_csv("alias_join_people", "id,name\n1,alice\n2,bob\n3,carol\n");
    engine.catalog().register_table(cities);
    engine.catalog().register_table(people);

    auto aliased = engine.execute_query(
        "SELECT c.name, p.id FROM alias_join_cities c JOIN alias_join_people p ON c.name = p.name;");
    ONYX_ASSERT(aliased.status.is_ok());
    ONYX_ASSERT(aliased.table->batch(0)->num_rows() == 3);
    ONYX_ASSERT(std::string(aliased.table->batch(0)->column(0)->get_string(0)) == "alice");
    ONYX_ASSERT(aliased.table->batch(0)->column(1)->get_scalar(1).as_double() == 2.0);

    auto filtered = engine.execute_query(
        "SELECT p.id FROM alias_join_cities c JOIN alias_join_people p ON c.name = p.name WHERE c.city = 'sf';");
    ONYX_ASSERT(filtered.status.is_ok());
    ONYX_ASSERT(filtered.table->batch(0)->num_rows() == 1);
    ONYX_ASSERT(filtered.table->batch(0)->column(0)->get_scalar(0).as_double() == 2.0);

    auto qualified = engine.execute_query(
        "SELECT alias_join_cities.name FROM alias_join_cities JOIN alias_join_people ON alias_join_cities.name = alias_join_people.name;");
    ONYX_ASSERT(qualified.status.is_ok());
    ONYX_ASSERT(std::string(qualified.table->batch(0)->column(0)->get_string(0)) == "alice");
}
