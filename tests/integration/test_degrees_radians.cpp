#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"
#include <cmath>

ONYX_TEST(SqlDegreesAndRadiansConvertAngles) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv("angle_people", "id\n1\n");
    engine.catalog().register_table(tbl);
    auto degrees = engine.execute_query("SELECT DEGREES(1) FROM angle_people;");
    ONYX_ASSERT(degrees.status.is_ok());
    ONYX_ASSERT(std::abs(degrees.table->batch(0)->column(0)->get_scalar(0).as_double() - 57.29577951308232) < 1e-6);
    auto radians = engine.execute_query("SELECT RADIANS(180) FROM angle_people;");
    ONYX_ASSERT(radians.status.is_ok());
    ONYX_ASSERT(std::abs(radians.table->batch(0)->column(0)->get_scalar(0).as_double() - 3.141592653589793) < 1e-9);
}
