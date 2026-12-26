#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"
#include <string>

ONYX_TEST(SqlReplaceSubstitutesText) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv(
        "replace_people",
        "id,name\n1,alice\n2,carol\n");
    engine.catalog().register_table(tbl);

    auto result = engine.execute_query("SELECT REPLACE(name, 'a', 'x') FROM replace_people;");
    ONYX_ASSERT(result.status.is_ok());
    ONYX_ASSERT(std::string(result.table->batch(0)->column(0)->get_string(0)) == "xlice");
    ONYX_ASSERT(std::string(result.table->batch(0)->column(0)->get_string(1)) == "cxrol");
}
