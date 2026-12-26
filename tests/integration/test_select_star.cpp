#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"

ONYX_TEST(SelectStarKeepsColumnNames) {
    auto& engine = onyx::execution::QueryEngine::instance();
    engine.catalog().register_table(onyx::storage::Table::from_csv(
        "star_rows",
        "id,name,status\n1,alice,1\n2,bob,2\n"));
    auto result = engine.execute_query("SELECT * FROM star_rows;");
    ONYX_ASSERT(result.status.is_ok());
    ONYX_ASSERT(result.table != nullptr);
    ONYX_ASSERT_EQ(result.table->schema()->num_fields(), 3u);
    ONYX_ASSERT_EQ(result.table->schema()->field(0).name, std::string("id"));
    ONYX_ASSERT_EQ(result.table->schema()->field(1).name, std::string("name"));
    ONYX_ASSERT_EQ(result.table->schema()->field(2).name, std::string("status"));
    ONYX_ASSERT_EQ(result.table->num_rows(), 2u);
}
