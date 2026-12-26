#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"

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

ONYX_TEST(SqlWhereEvaluatesFunctionsAndArithmetic) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv(
        "where_expr_people",
        "id,name,latency\n1,alice,10\n2,bob,20\n3,carol,30\n4,dave,40\n5,erin,50\n");
    engine.catalog().register_table(tbl);

    auto length_eq = run_sql("SELECT name FROM where_expr_people WHERE LENGTH(name) = 3;");
    ONYX_ASSERT(length_eq->batch(0)->num_rows() == 1);
    ONYX_ASSERT(name_at(length_eq, 0) == "bob");

    auto upper = run_sql("SELECT name FROM where_expr_people WHERE UPPER(name) = 'ALICE';");
    ONYX_ASSERT(upper->batch(0)->num_rows() == 1);
    ONYX_ASSERT(name_at(upper, 0) == "alice");

    auto lower = run_sql("SELECT name FROM where_expr_people WHERE LOWER(name) = 'erin';");
    ONYX_ASSERT(lower->batch(0)->num_rows() == 1);
    ONYX_ASSERT(name_at(lower, 0) == "erin");

    auto arith = run_sql("SELECT name FROM where_expr_people WHERE latency + 1 > 40;");
    ONYX_ASSERT(arith->batch(0)->num_rows() == 2);
    ONYX_ASSERT(name_at(arith, 0) == "dave");
    ONYX_ASSERT(name_at(arith, 1) == "erin");

    auto mul = run_sql("SELECT name FROM where_expr_people WHERE id * 2 = 4;");
    ONYX_ASSERT(mul->batch(0)->num_rows() == 1);
    ONYX_ASSERT(name_at(mul, 0) == "bob");
}
