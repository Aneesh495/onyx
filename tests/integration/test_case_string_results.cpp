#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"

ONYX_TEST(SqlCaseReturnsStringResults) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv("case_people", "id,status\n1,2\n2,1\n3,1\n");
    engine.catalog().register_table(tbl);

    auto result = engine.execute_query("SELECT CASE WHEN status = 1 THEN 'yes' ELSE 'no' END FROM case_people;");
    ONYX_ASSERT(result.status.is_ok());
    ONYX_ASSERT(result.table->schema()->field(0).type.id == onyx::TypeId::STRING);
    ONYX_ASSERT(std::string(result.table->batch(0)->column(0)->get_string(0)) == "no");
    ONYX_ASSERT(std::string(result.table->batch(0)->column(0)->get_string(1)) == "yes");
    ONYX_ASSERT(std::string(result.table->batch(0)->column(0)->get_string(2)) == "yes");

    auto numeric = engine.execute_query("SELECT CASE WHEN status = 1 THEN 10 ELSE 20 END FROM case_people;");
    ONYX_ASSERT(numeric.status.is_ok());
    ONYX_ASSERT(numeric.table->batch(0)->column(0)->get_scalar(0).as_double() == 20.0);
    ONYX_ASSERT(numeric.table->batch(0)->column(0)->get_scalar(1).as_double() == 10.0);
}
