#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"

ONYX_TEST(SqlBooleanLiteralPredicatesFilterRows) {
    auto& engine = onyx::execution::QueryEngine::instance();
    engine.catalog().register_table(onyx::storage::Table::from_csv(
        "bool_pred_people",
        "id,name\n1,alice\n2,bob\n3,carol\n"));

    auto falsy = engine.execute_query("SELECT id FROM bool_pred_people WHERE FALSE;");
    ONYX_ASSERT(falsy.status.is_ok());
    ONYX_ASSERT(falsy.table != nullptr);
    ONYX_ASSERT_EQ(falsy.table->num_rows(), 0u);

    auto truthy = engine.execute_query("SELECT id FROM bool_pred_people WHERE TRUE;");
    ONYX_ASSERT(truthy.status.is_ok());
    ONYX_ASSERT_EQ(truthy.table->num_rows(), 3u);

    auto zero = engine.execute_query("SELECT id FROM bool_pred_people WHERE 0;");
    ONYX_ASSERT(zero.status.is_ok());
    ONYX_ASSERT_EQ(zero.table->num_rows(), 0u);

    auto unknown = engine.execute_query("SELECT id FROM bool_pred_people WHERE NULL;");
    ONYX_ASSERT(unknown.status.is_ok());
    ONYX_ASSERT_EQ(unknown.table->num_rows(), 0u);

    auto or_false = engine.execute_query("SELECT id FROM bool_pred_people WHERE id = 1 OR FALSE;");
    ONYX_ASSERT(or_false.status.is_ok());
    ONYX_ASSERT_EQ(or_false.table->num_rows(), 1u);
    ONYX_ASSERT_EQ(or_false.table->batch(0)->column("id")->get_scalar(0).as_double(), 1.0);

    auto and_false = engine.execute_query("SELECT id FROM bool_pred_people WHERE id = 1 AND FALSE;");
    ONYX_ASSERT(and_false.status.is_ok());
    ONYX_ASSERT_EQ(and_false.table->num_rows(), 0u);
    auto having_false = engine.execute_query("SELECT COUNT(*) FROM bool_pred_people GROUP BY name HAVING FALSE;");
    ONYX_ASSERT(having_false.status.is_ok());
    ONYX_ASSERT_EQ(having_false.table ? having_false.table->num_rows() : 0u, 0u);
}
