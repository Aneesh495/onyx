#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"

ONYX_TEST(SqlRejectsTrailingTokens) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv(
        "trailing_people",
        "id\n1\n2\n3\n");
    engine.catalog().register_table(tbl);
    auto comma = engine.execute_query("SELECT id FROM trailing_people LIMIT 2, 2");
    ONYX_ASSERT(!comma.status.is_ok());
    auto ok = engine.execute_query("SELECT id FROM trailing_people LIMIT 1;");
    ONYX_ASSERT(ok.status.is_ok());
}
