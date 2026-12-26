#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"
#include <string>

namespace {
std::string name_at(const std::shared_ptr<onyx::storage::Table>& table, size_t row) {
    return std::string(table->batch(0)->column(0)->get_string(row));
}
}

ONYX_TEST(SqlNotLikeExcludesMatchingText) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv(
        "not_like_people",
        "id,name\n1,alice\n2,bob\n3,carol\n4,dave\n5,erin\n");
    engine.catalog().register_table(tbl);

    auto infix = engine.execute_query("SELECT name FROM not_like_people WHERE name NOT LIKE 'a%';");
    ONYX_ASSERT(infix.status.is_ok());
    ONYX_ASSERT(infix.table->batch(0)->num_rows() == 4);
    ONYX_ASSERT(name_at(infix.table, 0) == "bob");
    ONYX_ASSERT(name_at(infix.table, 3) == "erin");

    auto prefix = engine.execute_query("SELECT name FROM not_like_people WHERE NOT name LIKE 'a%';");
    ONYX_ASSERT(prefix.status.is_ok());
    ONYX_ASSERT(prefix.table->batch(0)->num_rows() == 4);
    ONYX_ASSERT(name_at(prefix.table, 0) == "bob");

    auto like = engine.execute_query("SELECT name FROM not_like_people WHERE name LIKE 'a%';");
    ONYX_ASSERT(like.status.is_ok());
    ONYX_ASSERT(like.table->batch(0)->num_rows() == 1);
    ONYX_ASSERT(name_at(like.table, 0) == "alice");
}
