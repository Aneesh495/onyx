#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"
#include <cmath>

namespace {
double count_of(const std::string& sql) {
    auto result = onyx::execution::QueryEngine::instance().execute_query(sql);
    ONYX_ASSERT(result.status.is_ok());
    ONYX_ASSERT(result.table != nullptr);
    return result.table->batch(0)->column(0)->get_scalar(0).as_double();
}
}

ONYX_TEST(SqlCompoundWherePredicatesAreApplied) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv(
        "compound_rows",
        "latency,status,device\n"
        "50,1,10\n"
        "150,1,200\n"
        "250,2,20\n"
        "1500,2,30\n"
        "1800,1,40\n");
    engine.catalog().register_table(tbl);

    ONYX_ASSERT_EQ(count_of("SELECT COUNT(*) FROM compound_rows WHERE latency >= 100 AND latency <= 500;"), 2.0);
    ONYX_ASSERT_EQ(count_of("SELECT COUNT(*) FROM compound_rows WHERE latency > 1000 OR status = 2;"), 3.0);
    ONYX_ASSERT_EQ(count_of("SELECT COUNT(*) FROM compound_rows WHERE status = 1 AND latency > 100;"), 2.0);
    ONYX_ASSERT_EQ(count_of("SELECT COUNT(*) FROM compound_rows WHERE 1000 < latency;"), 2.0);
    ONYX_ASSERT_EQ(count_of("SELECT COUNT(*) FROM compound_rows WHERE latency > device;"), 4.0);
    ONYX_ASSERT_EQ(count_of("SELECT COUNT(*) FROM compound_rows WHERE latency > 1000;"), 2.0);
}
