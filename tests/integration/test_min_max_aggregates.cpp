#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"
#include <cmath>

namespace {
std::shared_ptr<onyx::storage::Table> run_sql(const std::string& sql) {
    auto result = onyx::execution::QueryEngine::instance().execute_query(sql);
    ONYX_ASSERT(result.status.is_ok());
    ONYX_ASSERT(result.table != nullptr);
    return result.table;
}

double cell(const std::shared_ptr<onyx::storage::Table>& table, size_t column) {
    return table->batch(0)->column(column)->get_scalar(0).as_double();
}
}

ONYX_TEST(SqlMinMaxReturnExtremesNotSum) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv(
        "minmax_scores", "score,bucket\n10.5,1\n25.0,2\n5.5,1\n40.0,2\n15.0,1\n");
    engine.catalog().register_table(tbl);

    auto min_res = run_sql("SELECT MIN(score) FROM minmax_scores;");
    ONYX_ASSERT(std::abs(cell(min_res, 0) - 5.5) < 1e-9);

    auto max_res = run_sql("SELECT MAX(score) FROM minmax_scores;");
    ONYX_ASSERT(std::abs(cell(max_res, 0) - 40.0) < 1e-9);

    auto filtered_min = run_sql("SELECT MIN(score) FROM minmax_scores WHERE bucket = 2;");
    ONYX_ASSERT(std::abs(cell(filtered_min, 0) - 25.0) < 1e-9);

    auto empty_min = run_sql("SELECT MIN(score) FROM minmax_scores WHERE score > 1000;");
    ONYX_ASSERT(empty_min->batch(0)->column(0)->get_scalar(0).is_null());

    auto sum_res = run_sql("SELECT SUM(score) FROM minmax_scores;");
    ONYX_ASSERT(std::abs(cell(sum_res, 0) - 96.0) < 1e-9);
}
