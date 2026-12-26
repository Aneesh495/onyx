#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"
#include <cmath>
#include <string>

ONYX_TEST(SqlGreatestAndLeast) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv(
        "greatest_people",
        "id,name\n1,alice\n2,bob\n3,carol\n");
    engine.catalog().register_table(tbl);
    auto greatest = engine.execute_query("SELECT GREATEST(id, 2) FROM greatest_people;");
    ONYX_ASSERT(greatest.status.is_ok());
    ONYX_ASSERT(std::abs(greatest.table->batch(0)->column(0)->get_scalar(0).as_double() - 2.0) < 1e-9);
    ONYX_ASSERT(std::abs(greatest.table->batch(0)->column(0)->get_scalar(2).as_double() - 3.0) < 1e-9);
    auto least = engine.execute_query("SELECT LEAST(id, 2) FROM greatest_people;");
    ONYX_ASSERT(least.status.is_ok());
    ONYX_ASSERT(std::abs(least.table->batch(0)->column(0)->get_scalar(0).as_double() - 1.0) < 1e-9);
    ONYX_ASSERT(std::abs(least.table->batch(0)->column(0)->get_scalar(2).as_double() - 2.0) < 1e-9);
}
