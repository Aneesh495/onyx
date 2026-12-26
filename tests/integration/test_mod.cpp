#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"
#include <cmath>
#include <string>

ONYX_TEST(SqlModReturnsRemainder) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv(
        "mod_people",
        "id,value\n1,1\n2,2\n3,3\n");
    engine.catalog().register_table(tbl);
    auto result = engine.execute_query("SELECT MOD(id, 2) FROM mod_people;");
    ONYX_ASSERT(result.status.is_ok());
    ONYX_ASSERT(std::abs(result.table->batch(0)->column(0)->get_scalar(0).as_double() - 1.0) < 1e-9);
    ONYX_ASSERT(std::abs(result.table->batch(0)->column(0)->get_scalar(1).as_double() - 0.0) < 1e-9);
}
