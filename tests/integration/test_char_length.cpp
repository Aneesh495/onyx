#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"
#include <cmath>

ONYX_TEST(SqlCharLengthCountsCharacters) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv(
        "char_length_people",
        "id,name\n1,alice\n2,bob\n3,carol\n");
    engine.catalog().register_table(tbl);
    auto result = engine.execute_query("SELECT CHAR_LENGTH(name) FROM char_length_people;");
    ONYX_ASSERT(result.status.is_ok());
    ONYX_ASSERT(std::abs(result.table->batch(0)->column(0)->get_scalar(0).as_double() - 5.0) < 1e-9);
    ONYX_ASSERT(std::abs(result.table->batch(0)->column(0)->get_scalar(1).as_double() - 3.0) < 1e-9);
}
