#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"

ONYX_TEST(SqlAggregateLiteralArguments) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto people = onyx::storage::Table::from_csv("agg_lit_people", "id,name\n1,alice\n2,bob\n3,carol\n");
    engine.catalog().register_table(people);
    auto cities = onyx::storage::Table::from_csv("agg_lit_cities", "name,city\nalice,nyc\nbob,sf\ncarol,nyc\n");
    engine.catalog().register_table(cities);
    auto nulls = onyx::storage::Table::from_csv("agg_lit_nulls", "id,name\n1,a\n,b\n3,c\n");
    engine.catalog().register_table(nulls);

    auto sum_one = engine.execute_query("SELECT SUM(1) FROM agg_lit_people;");
    ONYX_ASSERT(sum_one.status.is_ok());
    ONYX_ASSERT(sum_one.table->batch(0)->column(0)->get_scalar(0).as_double() == 3.0);

    auto sum_expr = engine.execute_query("SELECT SUM(id + 1) FROM agg_lit_people;");
    ONYX_ASSERT(sum_expr.status.is_ok());
    ONYX_ASSERT(sum_expr.table->batch(0)->column(0)->get_scalar(0).as_double() == 9.0);

    auto grouped = engine.execute_query("SELECT city, SUM(1) FROM agg_lit_cities GROUP BY city ORDER BY city ASC;");
    ONYX_ASSERT(grouped.status.is_ok());
    ONYX_ASSERT(grouped.table->batch(0)->num_rows() == 2);
    ONYX_ASSERT(grouped.table->batch(0)->column(1)->get_scalar(0).as_double() == 2.0);
    ONYX_ASSERT(grouped.table->batch(0)->column(1)->get_scalar(1).as_double() == 1.0);

    auto counted = engine.execute_query("SELECT city, COUNT(1) FROM agg_lit_cities GROUP BY city ORDER BY city ASC;");
    ONYX_ASSERT(counted.status.is_ok());
    ONYX_ASSERT(counted.table->batch(0)->column(1)->get_scalar(0).as_double() == 2.0);

    auto star = engine.execute_query("SELECT COUNT(*) FROM agg_lit_nulls;");
    ONYX_ASSERT(star.status.is_ok());
    ONYX_ASSERT(star.table->batch(0)->column(0)->get_scalar(0).as_double() == 3.0);

    auto both = engine.execute_query("SELECT COUNT(*), COUNT(id) FROM agg_lit_nulls;");
    ONYX_ASSERT(both.status.is_ok());
    ONYX_ASSERT(both.table->batch(0)->column(0)->get_scalar(0).as_double() == 3.0);
    ONYX_ASSERT(both.table->batch(0)->column(1)->get_scalar(0).as_double() == 2.0);
}
