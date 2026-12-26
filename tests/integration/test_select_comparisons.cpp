#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"

ONYX_TEST(SqlSelectEvaluatesComparisons) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv(
        "select_cmp_people",
        "id,name,latency\n1,alice,10\n2,bob,20\n3,carol,30\n");
    engine.catalog().register_table(tbl);

    auto numeric = engine.execute_query("SELECT latency > 15 FROM select_cmp_people;");
    ONYX_ASSERT(numeric.status.is_ok());
    ONYX_ASSERT(numeric.table->batch(0)->num_rows() == 3);
    ONYX_ASSERT(!numeric.table->batch(0)->column(0)->get_scalar(0).as_double());
    ONYX_ASSERT(numeric.table->batch(0)->column(0)->get_scalar(1).as_double() != 0.0);
    ONYX_ASSERT(numeric.table->batch(0)->column(0)->get_scalar(2).as_double() != 0.0);
    ONYX_ASSERT(!numeric.table->batch(0)->column(0)->get_scalar(0).is_null());

    auto text = engine.execute_query("SELECT name = 'bob' FROM select_cmp_people;");
    ONYX_ASSERT(text.status.is_ok());
    ONYX_ASSERT(text.table->batch(0)->column(0)->get_scalar(0).as_double() == 0.0);
    ONYX_ASSERT(text.table->batch(0)->column(0)->get_scalar(1).as_double() != 0.0);
    ONYX_ASSERT(!text.table->batch(0)->column(0)->get_scalar(1).is_null());
}
