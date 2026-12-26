#include "test_framework.hpp"
#include "onyx/execution/query_engine.hpp"
#include "onyx/storage/table.hpp"
#include <cmath>

ONYX_TEST(SqlTrigFunctionsEvaluateRadians) {
    auto& engine = onyx::execution::QueryEngine::instance();
    auto tbl = onyx::storage::Table::from_csv(
        "trig_people",
        "id\n1\n");
    engine.catalog().register_table(tbl);
    auto sine = engine.execute_query("SELECT SIN(0) FROM trig_people;");
    ONYX_ASSERT(sine.status.is_ok());
    ONYX_ASSERT(std::abs(sine.table->batch(0)->column(0)->get_scalar(0).as_double()) < 1e-9);
    auto cosine = engine.execute_query("SELECT COS(0) FROM trig_people;");
    ONYX_ASSERT(cosine.status.is_ok());
    ONYX_ASSERT(std::abs(cosine.table->batch(0)->column(0)->get_scalar(0).as_double() - 1.0) < 1e-9);
    auto pi = engine.execute_query("SELECT PI() FROM trig_people;");
    ONYX_ASSERT(pi.status.is_ok());
    ONYX_ASSERT(std::abs(pi.table->batch(0)->column(0)->get_scalar(0).as_double() - 3.141592653589793) < 1e-9);
}
