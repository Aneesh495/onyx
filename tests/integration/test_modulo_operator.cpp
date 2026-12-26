#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"
#include <cmath>

ONYX_TEST(SqlModuloOperatorReturnsRemainder) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv(
        "modulo_people",
        "id,name\n1,alice\n2,bob\n3,carol\n");
    engine.catalog().register_table(tbl);
    auto result = engine.execute_query("SELECT id % 2 FROM modulo_people;");
    ONYX_ASSERT(result.status.is_ok());
    ONYX_ASSERT(std::abs(result.table->batch(0)->column(0)->get_scalar(0).as_double() - 1.0) < 1e-9);
    ONYX_ASSERT(std::abs(result.table->batch(0)->column(0)->get_scalar(1).as_double()) < 1e-9);
    ONYX_ASSERT(std::abs(result.table->batch(0)->column(0)->get_scalar(2).as_double() - 1.0) < 1e-9);
}
