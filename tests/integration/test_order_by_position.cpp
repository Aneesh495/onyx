#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"

ONYX_TEST(SqlOrderBySelectPositionSortsDescending) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv(
        "order_pos_people",
        "id,score\n1,10\n2,30\n3,20\n");
    engine.catalog().register_table(tbl);

    auto desc = engine.execute_query("SELECT id FROM order_pos_people ORDER BY 1 DESC;");
    ONYX_ASSERT(desc.status.is_ok());
    ONYX_ASSERT(desc.table->batch(0)->num_rows() == 3);
    ONYX_ASSERT(desc.table->batch(0)->column(0)->get_scalar(0).as_double() == 3.0);
    ONYX_ASSERT(desc.table->batch(0)->column(0)->get_scalar(2).as_double() == 1.0);

    auto second = engine.execute_query(
        "SELECT score, id FROM order_pos_people ORDER BY 2 DESC;");
    ONYX_ASSERT(second.status.is_ok());
    ONYX_ASSERT(second.table->batch(0)->column(1)->get_scalar(0).as_double() == 3.0);

    auto alias = engine.execute_query(
        "SELECT id AS n FROM order_pos_people ORDER BY 1 DESC LIMIT 1;");
    ONYX_ASSERT(alias.status.is_ok());
    ONYX_ASSERT(alias.table->batch(0)->column(0)->get_scalar(0).as_double() == 3.0);
}
