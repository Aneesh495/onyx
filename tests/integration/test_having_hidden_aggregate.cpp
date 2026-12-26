#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"

ONYX_TEST(SqlHavingFiltersWhenAggregateIsNotSelected) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv("having_people", "id,status\n1,2\n2,1\n3,1\n");
    engine.catalog().register_table(tbl);

    auto filtered = engine.execute_query("SELECT status FROM having_people GROUP BY status HAVING COUNT(*) > 1;");
    ONYX_ASSERT(filtered.status.is_ok());
    ONYX_ASSERT(filtered.table->schema()->num_fields() == 1);
    ONYX_ASSERT(filtered.table->schema()->field(0).name == "status");
    ONYX_ASSERT(filtered.table->batch(0)->num_rows() == 1);
    ONYX_ASSERT(filtered.table->batch(0)->column(0)->get_scalar(0).as_double() == 1.0);

    auto kept = engine.execute_query("SELECT status, COUNT(*) FROM having_people GROUP BY status HAVING COUNT(*) > 1;");
    ONYX_ASSERT(kept.status.is_ok());
    ONYX_ASSERT(kept.table->batch(0)->num_rows() == 1);
}
