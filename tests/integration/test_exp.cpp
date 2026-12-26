#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"
#include <cmath>

ONYX_TEST(SqlExpReturnsExponential) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv(
        "exp_people",
        "id,name\n1,alice\n2,bob\n3,carol\n");
    engine.catalog().register_table(tbl);
    auto result = engine.execute_query("SELECT EXP(id) FROM exp_people;");
    ONYX_ASSERT(result.status.is_ok());
    ONYX_ASSERT(std::abs(result.table->batch(0)->column(0)->get_scalar(0).as_double() - std::exp(1.0)) < 1e-9);
}
