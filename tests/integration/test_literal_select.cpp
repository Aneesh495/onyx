#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"
#include <cmath>
#include <string>

ONYX_TEST(SqlSelectLiterals) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv(
        "literal_people",
        "id,name\n1,alice\n2,bob\n3,carol\n");
    engine.catalog().register_table(tbl);
    auto number = engine.execute_query("SELECT 1 FROM literal_people;");
    ONYX_ASSERT(number.status.is_ok());
    ONYX_ASSERT(std::abs(number.table->batch(0)->column(0)->get_scalar(0).as_double() - 1.0) < 1e-9);
    auto text = engine.execute_query("SELECT 'abc' FROM literal_people;");
    ONYX_ASSERT(text.status.is_ok());
    ONYX_ASSERT(std::string(text.table->batch(0)->column(0)->get_string(0)) == "abc");
}
