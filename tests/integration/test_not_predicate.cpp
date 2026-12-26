#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"

ONYX_TEST(SqlNotNegatesPredicate) {
    auto& engine = onyx::execution::QueryEngine::instance();
    engine.catalog().register_table(onyx::storage::Table::from_csv(
        "not_rows",
        "id,status,latency\n1,1,10\n2,2,20\n3,1,30\n4,2,40\n5,1,50\n"));

    auto negated = engine.execute_query("SELECT id FROM not_rows WHERE NOT status = 1;");
    ONYX_ASSERT(negated.status.is_ok());
    ONYX_ASSERT(negated.table != nullptr);
    ONYX_ASSERT_EQ(negated.table->num_rows(), 2u);

    auto combined = engine.execute_query("SELECT id FROM not_rows WHERE NOT status = 1 AND latency > 20;");
    ONYX_ASSERT(combined.status.is_ok());
    ONYX_ASSERT_EQ(combined.table->num_rows(), 1u);
    ONYX_ASSERT_EQ(combined.table->batch(0)->column("id")->get_scalar(0).as_double(), 4.0);
}
