#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"
#include <cmath>

ONYX_TEST(SqlWhereAppliesScalarFunctions) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv(
        "where_fn_people",
        "id,name\n1,alice\n2,bob\n3,carol\n");
    engine.catalog().register_table(tbl);

    auto sqrt_rows = engine.execute_query("SELECT id FROM where_fn_people WHERE SQRT(id) > 1.2;");
    ONYX_ASSERT(sqrt_rows.status.is_ok());
    ONYX_ASSERT(sqrt_rows.table->num_rows() == 2);
    ONYX_ASSERT(std::abs(sqrt_rows.table->batch(0)->column(0)->get_scalar(0).as_double() - 2.0) < 1e-9);
    ONYX_ASSERT(std::abs(sqrt_rows.table->batch(0)->column(0)->get_scalar(1).as_double() - 3.0) < 1e-9);

    auto abs_rows = engine.execute_query("SELECT id FROM where_fn_people WHERE ABS(id - 2) > 0;");
    ONYX_ASSERT(abs_rows.status.is_ok());
    ONYX_ASSERT(abs_rows.table->num_rows() == 2);
    ONYX_ASSERT(std::abs(abs_rows.table->batch(0)->column(0)->get_scalar(0).as_double() - 1.0) < 1e-9);
    ONYX_ASSERT(std::abs(abs_rows.table->batch(0)->column(0)->get_scalar(1).as_double() - 3.0) < 1e-9);
}
