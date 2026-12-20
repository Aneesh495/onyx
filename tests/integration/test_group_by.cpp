#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"
#include <cmath>
#include <map>

ONYX_TEST(SqlGroupByComputesPerGroupAggregates) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv(
        "group_by_rows",
        "status,latency\n1,10\n2,100\n1,30\n2,300\n1,20\n");
    engine.catalog().register_table(tbl);

    auto res = engine.execute_query("SELECT status, COUNT(*), SUM(latency) FROM group_by_rows GROUP BY status;");
    ONYX_ASSERT(res.status.is_ok());
    ONYX_ASSERT(res.table != nullptr);
    ONYX_ASSERT_EQ(res.table->num_rows(), 2u);

    auto batch = res.table->batch(0);
    std::map<double, std::pair<double, double>> groups;
    for (size_t i = 0; i < batch->num_rows(); ++i) {
        double key = batch->column(0)->get_scalar(i).as_double();
        double count = batch->column(1)->get_scalar(i).as_double();
        double sum = batch->column(2)->get_scalar(i).as_double();
        groups[key] = {count, sum};
    }
    ONYX_ASSERT_EQ(groups[1.0].first, 3.0);
    ONYX_ASSERT(std::abs(groups[1.0].second - 60.0) < 1e-9);
    ONYX_ASSERT_EQ(groups[2.0].first, 2.0);
    ONYX_ASSERT(std::abs(groups[2.0].second - 400.0) < 1e-9);

    auto keys = engine.execute_query("SELECT status FROM group_by_rows GROUP BY status;");
    ONYX_ASSERT(keys.status.is_ok());
    ONYX_ASSERT_EQ(keys.table->num_rows(), 2u);
    ONYX_ASSERT(!keys.table->batch(0)->column(0)->get_scalar(0).is_null());
}
