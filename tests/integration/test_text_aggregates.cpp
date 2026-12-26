#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"
#include <cmath>
#include <string>

namespace {
std::shared_ptr<onyx::storage::Table> run_sql(const std::string& sql) {
    auto result = onyx::execution::QueryEngine::instance().execute_query(sql);
    ONYX_ASSERT(result.status.is_ok());
    ONYX_ASSERT(result.table != nullptr);
    return result.table;
}

std::string text_cell(const std::shared_ptr<onyx::storage::Table>& table, size_t row, size_t column) {
    auto value = table->batch(0)->column(column)->get_scalar(row);
    ONYX_ASSERT(!value.is_null());
    return value.get<std::string>();
}
}

ONYX_TEST(SqlTextAggregatesCountAndExtremes) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv(
        "text_agg_people",
        "id,name,status\n1,alice,1\n2,bob,2\n3,,1\n4,carol,2\n5,erin,1\n");
    engine.catalog().register_table(tbl);

    auto counted = run_sql("SELECT COUNT(name) FROM text_agg_people;");
    ONYX_ASSERT(std::abs(counted->batch(0)->column(0)->get_scalar(0).as_double() - 4.0) < 1e-9);

    auto counted_all = run_sql("SELECT COUNT(*) FROM text_agg_people;");
    ONYX_ASSERT(std::abs(counted_all->batch(0)->column(0)->get_scalar(0).as_double() - 5.0) < 1e-9);

    auto extremes = run_sql("SELECT MIN(name), MAX(name) FROM text_agg_people;");
    ONYX_ASSERT(text_cell(extremes, 0, 0) == "alice");
    ONYX_ASSERT(text_cell(extremes, 0, 1) == "erin");

    auto grouped = run_sql("SELECT status, MIN(name), MAX(name) FROM text_agg_people GROUP BY status;");
    ONYX_ASSERT(grouped->batch(0)->num_rows() == 2);
    bool saw_one = false;
    bool saw_two = false;
    for (size_t row = 0; row < grouped->batch(0)->num_rows(); ++row) {
        double status = grouped->batch(0)->column(0)->get_scalar(row).as_double();
        std::string lo = text_cell(grouped, row, 1);
        std::string hi = text_cell(grouped, row, 2);
        if (std::abs(status - 1.0) < 1e-9) {
            ONYX_ASSERT(lo == "alice");
            ONYX_ASSERT(hi == "erin");
            saw_one = true;
        } else if (std::abs(status - 2.0) < 1e-9) {
            ONYX_ASSERT(lo == "bob");
            ONYX_ASSERT(hi == "carol");
            saw_two = true;
        }
    }
    ONYX_ASSERT(saw_one && saw_two);

    auto numeric = run_sql("SELECT MIN(id), MAX(id) FROM text_agg_people;");
    ONYX_ASSERT(std::abs(numeric->batch(0)->column(0)->get_scalar(0).as_double() - 1.0) < 1e-9);
    ONYX_ASSERT(std::abs(numeric->batch(0)->column(1)->get_scalar(0).as_double() - 5.0) < 1e-9);
}
