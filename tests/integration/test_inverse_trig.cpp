#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"
#include <cmath>

ONYX_TEST(SqlInverseTrigEvaluatesRadians) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv("invtrig_people", "id\n1\n");
    engine.catalog().register_table(tbl);
    auto asin_zero = engine.execute_query("SELECT ASIN(0) FROM invtrig_people;");
    ONYX_ASSERT(asin_zero.status.is_ok());
    ONYX_ASSERT(std::abs(asin_zero.table->batch(0)->column(0)->get_scalar(0).as_double()) < 1e-9);
    auto acos_one = engine.execute_query("SELECT ACOS(1) FROM invtrig_people;");
    ONYX_ASSERT(acos_one.status.is_ok());
    ONYX_ASSERT(std::abs(acos_one.table->batch(0)->column(0)->get_scalar(0).as_double()) < 1e-9);
    auto atan_zero = engine.execute_query("SELECT ATAN(0) FROM invtrig_people;");
    ONYX_ASSERT(atan_zero.status.is_ok());
    ONYX_ASSERT(std::abs(atan_zero.table->batch(0)->column(0)->get_scalar(0).as_double()) < 1e-9);
}
