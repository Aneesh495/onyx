#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"

ONYX_TEST(CsvTextColumnsKeepValuesAndFilter) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv(
        "csv_text_rows",
        "id,name\n1,alice\n2,bob\n3,\n4,carol\n");
    engine.catalog().register_table(tbl);

    auto names = engine.execute_query("SELECT name FROM csv_text_rows;");
    ONYX_ASSERT(names.status.is_ok());
    ONYX_ASSERT(names.table != nullptr);
    ONYX_ASSERT_EQ(names.table->num_rows(), 4u);
    auto batch = names.table->batch(0);
    ONYX_ASSERT(batch != nullptr);
    auto col = batch->column("name");
    ONYX_ASSERT(col != nullptr);
    ONYX_ASSERT_EQ(col->get_scalar(0).to_string(), std::string("alice"));
    ONYX_ASSERT_EQ(col->get_scalar(1).to_string(), std::string("bob"));
    ONYX_ASSERT(col->get_scalar(2).is_null());
    ONYX_ASSERT_EQ(col->get_scalar(3).to_string(), std::string("carol"));

    auto eq = engine.execute_query("SELECT name FROM csv_text_rows WHERE name = 'bob';");
    ONYX_ASSERT(eq.status.is_ok());
    ONYX_ASSERT_EQ(eq.table->num_rows(), 1u);

    auto like = engine.execute_query("SELECT name FROM csv_text_rows WHERE name LIKE 'a%';");
    ONYX_ASSERT(like.status.is_ok());
    ONYX_ASSERT_EQ(like.table->num_rows(), 1u);

    auto partial = onyx::storage::Table::from_csv("csv_partial_num", "code\n12abc\n7\n");
    ONYX_ASSERT_EQ(partial->batch(0)->column("code")->get_scalar(0).to_string(), std::string("12abc"));
}
