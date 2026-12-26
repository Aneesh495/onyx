#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"
#include <cmath>

ONYX_TEST(SqlUnaryMinusNegatesValues) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv(
        "unary_people",
        "id,name\n1,alice\n2,bob\n3,carol\n");
    engine.catalog().register_table(tbl);

    auto selected = engine.execute_query("SELECT -id FROM unary_people;");
    ONYX_ASSERT(selected.status.is_ok());
    ONYX_ASSERT(std::abs(selected.table->batch(0)->column(0)->get_scalar(0).as_double() + 1.0) < 1e-9);
    ONYX_ASSERT(std::abs(selected.table->batch(0)->column(0)->get_scalar(2).as_double() + 3.0) < 1e-9);

    auto ordered = engine.execute_query("SELECT id FROM unary_people ORDER BY -id;");
    ONYX_ASSERT(ordered.status.is_ok());
    ONYX_ASSERT(std::abs(ordered.table->batch(0)->column(0)->get_scalar(0).as_double() - 3.0) < 1e-9);
    ONYX_ASSERT(std::abs(ordered.table->batch(0)->column(0)->get_scalar(2).as_double() - 1.0) < 1e-9);
}
