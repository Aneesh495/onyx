#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"

ONYX_TEST(GroupByKeepsStringKeys) {
    auto& engine = onyx::execution::QueryEngine::instance();
    engine.catalog().register_table(onyx::storage::Table::from_csv(
        "group_string_rows",
        "id,name\n1,erin\n2,alice\n3,alice\n"));
    auto grouped = engine.execute_query("SELECT name, COUNT(*) FROM group_string_rows GROUP BY name;");
    ONYX_ASSERT(grouped.status.is_ok());
    ONYX_ASSERT(grouped.table != nullptr);
    ONYX_ASSERT_EQ(grouped.table->num_rows(), 2u);
    auto col = grouped.table->batch(0)->column("name");
    ONYX_ASSERT(col != nullptr);
    bool saw_alice = false;
    bool saw_erin = false;
    for (size_t i = 0; i < grouped.table->batch(0)->num_rows(); ++i) {
        auto value = col->get_scalar(i).to_string();
        if (value == "alice") saw_alice = true;
        if (value == "erin") saw_erin = true;
    }
    ONYX_ASSERT(saw_alice);
    ONYX_ASSERT(saw_erin);
}
