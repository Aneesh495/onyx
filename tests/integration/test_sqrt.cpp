#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"
#include <cmath>
#include <string>

ONYX_TEST(SqlSqrtReturnsSquareRoot) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv(
        "sqrt_people",
        "id,value\n1,1\n4,4\n");
    engine.catalog().register_table(tbl);
    auto result = engine.execute_query("SELECT SQRT(id) FROM sqrt_people;");
    ONYX_ASSERT(result.status.is_ok());
    ONYX_ASSERT(std::abs(result.table->batch(0)->column(0)->get_scalar(0).as_double() - 1.0) < 1e-9);
    ONYX_ASSERT(std::abs(result.table->batch(0)->column(0)->get_scalar(1).as_double() - 2.0) < 1e-9);
}
