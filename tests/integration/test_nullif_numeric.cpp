#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"

ONYX_TEST(SqlNullifReturnsNumericArgumentWhenUnequal) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv("nullif_people", "id\n4\n");
    engine.catalog().register_table(tbl);
    auto unequal = engine.execute_query("SELECT NULLIF(1, 2) FROM nullif_people;");
    ONYX_ASSERT(unequal.status.is_ok());
    ONYX_ASSERT(unequal.table->batch(0)->column(0)->get_scalar(0).as_double() == 1.0);
    auto equal = engine.execute_query("SELECT NULLIF(1, 1) FROM nullif_people;");
    ONYX_ASSERT(equal.status.is_ok());
    ONYX_ASSERT(equal.table->batch(0)->column(0)->get_scalar(0).is_null());
    auto text = engine.execute_query("SELECT NULLIF('a', 'b') FROM nullif_people;");
    ONYX_ASSERT(text.status.is_ok());
    ONYX_ASSERT(text.table->batch(0)->column(0)->get_scalar(0).get<std::string>() == "a");
}
