#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"
#include <string>

ONYX_TEST(SqlCoalesceReturnsFirstNonNull) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv(
        "coalesce_people",
        "id,name\n1,alice\n2,bob\n3,\n4,carol\n");
    engine.catalog().register_table(tbl);

    auto result = engine.execute_query("SELECT COALESCE(name, 'missing') FROM coalesce_people;");
    ONYX_ASSERT(result.status.is_ok());
    ONYX_ASSERT(result.table->batch(0)->num_rows() == 4);
    ONYX_ASSERT(std::string(result.table->batch(0)->column(0)->get_string(0)) == "alice");
    ONYX_ASSERT(std::string(result.table->batch(0)->column(0)->get_string(2)) == "missing");
    ONYX_ASSERT(!result.table->batch(0)->column(0)->get_scalar(2).is_null());
}
