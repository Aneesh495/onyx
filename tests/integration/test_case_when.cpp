#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"

ONYX_TEST(SqlCaseWhenSelectsMatchingBranch) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv(
        "case_people",
        "id,status\n1,1\n2,2\n3,1\n");
    engine.catalog().register_table(tbl);

    auto searched = engine.execute_query(
        "SELECT CASE WHEN status = 1 THEN 10 ELSE 20 END FROM case_people;");
    ONYX_ASSERT(searched.status.is_ok());
    ONYX_ASSERT(searched.table->batch(0)->column(0)->get_scalar(0).as_double() == 10.0);
    ONYX_ASSERT(searched.table->batch(0)->column(0)->get_scalar(1).as_double() == 20.0);
    ONYX_ASSERT(searched.table->batch(0)->column(0)->get_scalar(2).as_double() == 10.0);

    auto simple = engine.execute_query(
        "SELECT CASE status WHEN 2 THEN 7 ELSE 8 END FROM case_people;");
    ONYX_ASSERT(simple.status.is_ok());
    ONYX_ASSERT(simple.table->batch(0)->column(0)->get_scalar(0).as_double() == 8.0);
    ONYX_ASSERT(simple.table->batch(0)->column(0)->get_scalar(1).as_double() == 7.0);
}
