#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"

ONYX_TEST(SqlUnknownColumnIsRejected) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto cities = onyx::storage::Table::from_csv("unknown_col_cities", "name,city\nalice,nyc\nbob,sf\ncarol,nyc\n");
    engine.catalog().register_table(cities);

    auto missing_select = engine.execute_query("SELECT missing FROM unknown_col_cities;");
    ONYX_ASSERT(!missing_select.status.is_ok());

    auto missing_where = engine.execute_query("SELECT name FROM unknown_col_cities WHERE id = 1;");
    ONYX_ASSERT(!missing_where.status.is_ok());

    auto ok = engine.execute_query("SELECT name FROM unknown_col_cities WHERE city = 'sf';");
    ONYX_ASSERT(ok.status.is_ok());
    ONYX_ASSERT(ok.table->batch(0)->num_rows() == 1);
    ONYX_ASSERT(std::string(ok.table->batch(0)->column(0)->get_string(0)) == "bob");
}
