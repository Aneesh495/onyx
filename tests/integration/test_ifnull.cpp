#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"
#include <cmath>
#include <string>

ONYX_TEST(SqlIfnullReplacesNull) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv(
        "ifnull_people",
        "id,name\n1,alice\n2,\n");
    engine.catalog().register_table(tbl);
    auto result = engine.execute_query("SELECT IFNULL(name, 'missing') FROM ifnull_people;");
    ONYX_ASSERT(result.status.is_ok());
    ONYX_ASSERT(std::string(result.table->batch(0)->column(0)->get_string(0)) == "alice");
    ONYX_ASSERT(std::string(result.table->batch(0)->column(0)->get_string(1)) == "missing");
}
