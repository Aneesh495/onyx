#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"
#include <string>

namespace {
std::shared_ptr<onyx::storage::Table> run_sql(const std::string& sql) {
    auto result = onyx::execution::QueryEngine::instance().execute_query(sql);
    ONYX_ASSERT(result.status.is_ok());
    ONYX_ASSERT(result.table != nullptr);
    return result.table;
}

std::string name_at(const std::shared_ptr<onyx::storage::Table>& table, size_t row) {
    return std::string(table->batch(0)->column(0)->get_string(row));
}
}

ONYX_TEST(SqlOrderByExpressionsAndSecondaryKeys) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv(
        "order_expr_people",
        "id,name,status\n1,erin,1\n2,dave,2\n3,carol,1\n4,bob,2\n5,alice,1\n");
    engine.catalog().register_table(tbl);

    auto by_length = run_sql("SELECT name FROM order_expr_people ORDER BY LENGTH(name), name;");
    ONYX_ASSERT(by_length->batch(0)->num_rows() == 5);
    ONYX_ASSERT(name_at(by_length, 0) == "bob");
    ONYX_ASSERT(name_at(by_length, 1) == "dave");
    ONYX_ASSERT(name_at(by_length, 2) == "erin");
    ONYX_ASSERT(name_at(by_length, 3) == "alice");
    ONYX_ASSERT(name_at(by_length, 4) == "carol");

    auto secondary = run_sql("SELECT name FROM order_expr_people ORDER BY status DESC, name DESC;");
    ONYX_ASSERT(secondary->batch(0)->num_rows() == 5);
    ONYX_ASSERT(name_at(secondary, 0) == "dave");
    ONYX_ASSERT(name_at(secondary, 1) == "bob");
    ONYX_ASSERT(name_at(secondary, 2) == "erin");
    ONYX_ASSERT(name_at(secondary, 3) == "carol");
    ONYX_ASSERT(name_at(secondary, 4) == "alice");
}
