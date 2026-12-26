#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"

ONYX_TEST(SqlGroupByProjectsSelectListOrder) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv("group_people", "id,status\n1,2\n2,1\n3,1\n");
    engine.catalog().register_table(tbl);

    auto ordered = engine.execute_query("SELECT COUNT(*), status FROM group_people GROUP BY status;");
    ONYX_ASSERT(ordered.status.is_ok());
    ONYX_ASSERT(ordered.table->schema()->num_fields() == 2);
    ONYX_ASSERT(ordered.table->schema()->field(0).name == "COUNT");
    ONYX_ASSERT(ordered.table->schema()->field(1).name == "status");

    auto aliased = engine.execute_query("SELECT status AS s, COUNT(*) AS n FROM group_people GROUP BY status;");
    ONYX_ASSERT(aliased.status.is_ok());
    ONYX_ASSERT(aliased.table->schema()->field(0).name == "s");
    ONYX_ASSERT(aliased.table->schema()->field(1).name == "n");

    auto rejected = engine.execute_query("SELECT id, status FROM group_people GROUP BY status;");
    ONYX_ASSERT(!rejected.status.is_ok());
}
