#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"
#include <cmath>

ONYX_TEST(SqlCotEvaluates) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv("cot_people", "id\n1\n");
    engine.catalog().register_table(tbl);
    auto cot = engine.execute_query("SELECT COT(1) FROM cot_people;");
    ONYX_ASSERT(cot.status.is_ok());
    ONYX_ASSERT(std::abs(cot.table->batch(0)->column(0)->get_scalar(0).as_double() - (1.0 / std::tan(1.0))) < 1e-9);
}
