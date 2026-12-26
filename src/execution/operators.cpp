#include "onyx/execution/operator.hpp"
#include "onyx/kernels/kernel_launchers.hpp"
#include "onyx/common/error.hpp"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <string>
#include <unordered_map>
#include <vector>

namespace onyx::execution {

// ScanExecutor
ScanExecutor::ScanExecutor(std::shared_ptr<planner::PhysicalScan> plan, storage::Catalog& catalog)
    : plan_(std::move(plan)), catalog_(catalog) {}

void ScanExecutor::open([[maybe_unused]] ExecutionContext& ctx) {
    table_ = catalog_.get_table(plan_->table_name());
    batch_cursor_ = 0;
}

std::shared_ptr<storage::ColumnBatch> ScanExecutor::next([[maybe_unused]] ExecutionContext& ctx) {
    if (!table_ || batch_cursor_ >= table_->num_batches()) {
        return nullptr;
    }
    auto batch = table_->batch(batch_cursor_++);
    return batch;
}

void ScanExecutor::close([[maybe_unused]] ExecutionContext& ctx) {
    batch_cursor_ = 0;
}


namespace {

enum class Truth { False, True, Unknown };

struct EvalValue {
    bool ok{false};
    bool is_null{false};
    bool is_string{false};
    double number{0.0};
    std::string text;
};

EvalValue eval_value(const std::shared_ptr<sql::Expr>& expr, const storage::ColumnBatch& batch, size_t row, cudaStream_t stream) {
    EvalValue out;
    if (!expr) return out;
    if (auto lit = std::dynamic_pointer_cast<sql::LiteralExpr>(expr)) {
        out.ok = true;
        if (lit->value().is_null()) {
            out.is_null = true;
        } else if (lit->value().type().id == TypeId::STRING) {
            out.is_string = true;
            out.text = lit->value().get<std::string>();
        } else {
            out.number = lit->value().as_double();
        }
        return out;
    }
    if (auto func = std::dynamic_pointer_cast<sql::FunctionCallExpr>(expr)) {
        auto col = batch.column(func->function_name());
        if (!col) {
            std::string upper = func->function_name();
            for (char& c : upper) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            col = batch.column(upper);
        }
        if (!col) return out;
        if (col->is_on_device()) col->to_host(stream);
        ScalarValue v = col->get_scalar(row);
        out.ok = true;
        if (v.is_null()) out.is_null = true;
        else if (v.type().id == TypeId::STRING) {
            out.is_string = true;
            out.text = v.get<std::string>();
        } else out.number = v.as_double();
        return out;
    }
    if (auto col_ref = std::dynamic_pointer_cast<sql::ColumnRefExpr>(expr)) {
        auto col = batch.column(col_ref->column_name());
        if (!col) return out;
        if (col->is_on_device()) col->to_host(stream);
        ScalarValue v = col->get_scalar(row);
        out.ok = true;
        if (v.is_null()) out.is_null = true;
        else if (v.type().id == TypeId::STRING) {
            out.is_string = true;
            out.text = v.get<std::string>();
        } else out.number = v.as_double();
        return out;
    }
    return out;
}

bool is_comparison(sql::BinaryOp op) {
    switch (op) {
        case sql::BinaryOp::Equal:
        case sql::BinaryOp::NotEqual:
        case sql::BinaryOp::LessThan:
        case sql::BinaryOp::LessThanOrEqual:
        case sql::BinaryOp::GreaterThan:
        case sql::BinaryOp::GreaterThanOrEqual:
            return true;
        default:
            return false;
    }
}

Truth eval_predicate(const std::shared_ptr<sql::Expr>& expr, const storage::ColumnBatch& batch, size_t row, cudaStream_t stream, bool& supported) {
    if (auto is_null = std::dynamic_pointer_cast<sql::IsNullExpr>(expr)) {
        EvalValue value = eval_value(is_null->expr(), batch, row, stream);
        if (!value.ok) {
            supported = false;
            return Truth::Unknown;
        }
        bool matched = is_null->negated() ? !value.is_null : value.is_null;
        return matched ? Truth::True : Truth::False;
    }
    auto bin = std::dynamic_pointer_cast<sql::BinaryExpr>(expr);
    if (!bin) {
        supported = false;
        return Truth::Unknown;
    }
    if (bin->op() == sql::BinaryOp::And || bin->op() == sql::BinaryOp::Or) {
        Truth left = eval_predicate(bin->left(), batch, row, stream, supported);
        Truth right = eval_predicate(bin->right(), batch, row, stream, supported);
        if (bin->op() == sql::BinaryOp::And) {
            if (left == Truth::False || right == Truth::False) return Truth::False;
            if (left == Truth::True && right == Truth::True) return Truth::True;
            return Truth::Unknown;
        }
        if (left == Truth::True || right == Truth::True) return Truth::True;
        if (left == Truth::False && right == Truth::False) return Truth::False;
        return Truth::Unknown;
    }
    if (bin->op() == sql::BinaryOp::Like) {
        EvalValue left = eval_value(bin->left(), batch, row, stream);
        EvalValue right = eval_value(bin->right(), batch, row, stream);
        if (!left.ok || !right.ok) {
            supported = false;
            return Truth::Unknown;
        }
        if (left.is_null || right.is_null) return Truth::Unknown;
        if (!left.is_string || !right.is_string) {
            supported = false;
            return Truth::Unknown;
        }
        const std::string& value = left.text;
        const std::string& pattern = right.text;
        std::vector<char> prev(pattern.size() + 1, 0), cur(pattern.size() + 1, 0);
        prev[0] = 1;
        for (size_t j = 1; j <= pattern.size(); ++j) {
            if (pattern[j - 1] == '%') prev[j] = prev[j - 1];
        }
        for (size_t i = 1; i <= value.size(); ++i) {
            cur[0] = 0;
            for (size_t j = 1; j <= pattern.size(); ++j) {
                char pc = pattern[j - 1];
                if (pc == '%') cur[j] = cur[j - 1] || prev[j];
                else if (pc == '_' || pc == value[i - 1]) cur[j] = prev[j - 1];
                else cur[j] = 0;
            }
            prev.swap(cur);
        }
        return prev[pattern.size()] ? Truth::True : Truth::False;
    }
    if (!is_comparison(bin->op())) {
        supported = false;
        return Truth::Unknown;
    }
    EvalValue left = eval_value(bin->left(), batch, row, stream);
    EvalValue right = eval_value(bin->right(), batch, row, stream);
    if (!left.ok || !right.ok) {
        supported = false;
        return Truth::Unknown;
    }
    if (left.is_null || right.is_null) return Truth::Unknown;
    bool result = false;
    if (left.is_string || right.is_string) {
        if (!left.is_string || !right.is_string) return Truth::Unknown;
        switch (bin->op()) {
            case sql::BinaryOp::Equal: result = left.text == right.text; break;
            case sql::BinaryOp::NotEqual: result = left.text != right.text; break;
            case sql::BinaryOp::LessThan: result = left.text < right.text; break;
            case sql::BinaryOp::LessThanOrEqual: result = left.text <= right.text; break;
            case sql::BinaryOp::GreaterThan: result = left.text > right.text; break;
            case sql::BinaryOp::GreaterThanOrEqual: result = left.text >= right.text; break;
            default: break;
        }
        return result ? Truth::True : Truth::False;
    }
    switch (bin->op()) {
        case sql::BinaryOp::Equal: result = left.number == right.number; break;
        case sql::BinaryOp::NotEqual: result = left.number != right.number; break;
        case sql::BinaryOp::LessThan: result = left.number < right.number; break;
        case sql::BinaryOp::LessThanOrEqual: result = left.number <= right.number; break;
        case sql::BinaryOp::GreaterThan: result = left.number > right.number; break;
        case sql::BinaryOp::GreaterThanOrEqual: result = left.number >= right.number; break;
        default: break;
    }
    return result ? Truth::True : Truth::False;
}

bool is_simple_column_literal(const std::shared_ptr<sql::Expr>& predicate) {
    auto bin = std::dynamic_pointer_cast<sql::BinaryExpr>(predicate);
    if (!bin || !is_comparison(bin->op())) return false;
    auto col_ref = std::dynamic_pointer_cast<sql::ColumnRefExpr>(bin->left());
    auto lit = std::dynamic_pointer_cast<sql::LiteralExpr>(bin->right());
    return col_ref && lit;
}

} // namespace

// FilterExecutor
FilterExecutor::FilterExecutor(std::shared_ptr<planner::PhysicalFilter> plan, std::unique_ptr<PhysicalExecutor> child)
    : plan_(std::move(plan)), child_(std::move(child)) {}

void FilterExecutor::open(ExecutionContext& ctx) {
    if (child_) child_->open(ctx);
}

std::shared_ptr<storage::ColumnBatch> FilterExecutor::next(ExecutionContext& ctx) {
    if (!child_) return nullptr;
    auto input_batch = child_->next(ctx);
    if (!input_batch || input_batch->num_rows() == 0) return nullptr;

    bool scalar_filter = !is_simple_column_literal(plan_->predicate());
    if (!scalar_filter) {
        auto simple = std::dynamic_pointer_cast<sql::BinaryExpr>(plan_->predicate());
        if (simple) {
            auto ref = std::dynamic_pointer_cast<sql::ColumnRefExpr>(simple->left());
            auto lit = std::dynamic_pointer_cast<sql::LiteralExpr>(simple->right());
            if (simple->op() == sql::BinaryOp::Like) scalar_filter = true;
            if (ref) {
                auto col = input_batch->column(ref->column_name());
                if (col && col->type().id == TypeId::STRING) scalar_filter = true;
            }
            if (lit && lit->value().type().id == TypeId::STRING) scalar_filter = true;
        }
    }
    if (scalar_filter) {
        size_t n = input_batch->num_rows();
        std::vector<uint32_t> matched_ids;
        matched_ids.reserve(n);
        bool supported = true;
        for (size_t i = 0; i < n; ++i) {
            Truth t = eval_predicate(plan_->predicate(), *input_batch, i, ctx.stream(), supported);
            if (!supported) break;
            if (t == Truth::True) matched_ids.push_back(static_cast<uint32_t>(i));
        }
        if (supported) {
            ctx.record_metric(OperatorMetrics{
                .operator_name = "PhysicalFilter",
                .input_rows = n,
                .output_rows = matched_ids.size(),
                .kernel_time_us = 0.0,
                .memory_bytes_used = matched_ids.size() * sizeof(uint32_t)
            });
            if (matched_ids.empty()) return nullptr;
            return input_batch->filter(matched_ids.data(), matched_ids.size(), ctx.stream());
        }
    }

    auto bin_expr = std::dynamic_pointer_cast<sql::BinaryExpr>(plan_->predicate());
    if (!bin_expr) return input_batch;

    auto col_ref = std::dynamic_pointer_cast<sql::ColumnRefExpr>(bin_expr->left());
    auto lit = std::dynamic_pointer_cast<sql::LiteralExpr>(bin_expr->right());
    if (!col_ref || !lit) return input_batch;

    auto col = input_batch->column(col_ref->column_name());
    if (!col) return input_batch;

    kernels::CompareOp cmp_op = kernels::CompareOp::Equal;
    switch (bin_expr->op()) {
        case sql::BinaryOp::Equal:              cmp_op = kernels::CompareOp::Equal; break;
        case sql::BinaryOp::NotEqual:           cmp_op = kernels::CompareOp::NotEqual; break;
        case sql::BinaryOp::LessThan:           cmp_op = kernels::CompareOp::LessThan; break;
        case sql::BinaryOp::LessThanOrEqual:    cmp_op = kernels::CompareOp::LessThanOrEqual; break;
        case sql::BinaryOp::GreaterThan:        cmp_op = kernels::CompareOp::GreaterThan; break;
        case sql::BinaryOp::GreaterThanOrEqual: cmp_op = kernels::CompareOp::GreaterThanOrEqual; break;
        default: break;
    }

    size_t n = input_batch->num_rows();
    std::vector<uint32_t> matched_ids(n);
    uint32_t match_count = 0;

    auto start_time = std::chrono::high_resolution_clock::now();

    if (col->type().id == TypeId::FLOAT64) {
        kernels::launch_filter_column<double>(
            col->data<double>(), col->null_bitmap(), n, lit->value().as_double(), cmp_op,
            matched_ids.data(), &match_count, ctx.stream());
    } else if (col->type().id == TypeId::INT64) {
        kernels::launch_filter_column<int64_t>(
            col->data<int64_t>(), col->null_bitmap(), n, lit->value().as_int64(), cmp_op,
            matched_ids.data(), &match_count, ctx.stream());
    } else if (col->type().id == TypeId::INT32) {
        kernels::launch_filter_column<int32_t>(
            col->data<int32_t>(), col->null_bitmap(), n, static_cast<int32_t>(lit->value().as_int64()), cmp_op,
            matched_ids.data(), &match_count, ctx.stream());
    }

    auto end_time = std::chrono::high_resolution_clock::now();
    double us = std::chrono::duration_cast<std::chrono::microseconds>(end_time - start_time).count();

    ctx.record_metric(OperatorMetrics{
        .operator_name = "PhysicalFilter",
        .input_rows = n,
        .output_rows = match_count,
        .kernel_time_us = us,
        .memory_bytes_used = match_count * sizeof(uint32_t)
    });

    if (match_count == 0) return nullptr;
    return input_batch->filter(matched_ids.data(), match_count, ctx.stream());
}

void FilterExecutor::close(ExecutionContext& ctx) {
    if (child_) child_->close(ctx);
}


ScalarValue eval_select_expr(const std::shared_ptr<sql::Expr>& expr, const storage::ColumnBatch& batch, size_t row, cudaStream_t stream) {
    if (!expr) return ScalarValue::null(DataType(TypeId::FLOAT64));
    if (auto lit = std::dynamic_pointer_cast<sql::LiteralExpr>(expr)) return lit->value();
    if (auto col_ref = std::dynamic_pointer_cast<sql::ColumnRefExpr>(expr)) {
        auto col = batch.column(col_ref->column_name());
        if (!col) return ScalarValue::null(DataType(TypeId::FLOAT64));
        if (col->is_on_device()) col->to_host(stream);
        return col->get_scalar(row);
    }
    if (auto func = std::dynamic_pointer_cast<sql::FunctionCallExpr>(expr)) {
        std::string fname = func->function_name();
        for (char& c : fname) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (func->arguments().empty()) return ScalarValue::null(DataType(TypeId::FLOAT64));
        ScalarValue arg = eval_select_expr(func->arguments()[0], batch, row, stream);
        if (arg.is_null()) return arg;
        if (fname == "upper" || fname == "lower") {
            if (arg.type().id != TypeId::STRING) return ScalarValue::null(DataType(TypeId::STRING));
            std::string text = arg.get<std::string>();
            for (char& c : text) {
                c = static_cast<char>(fname == "upper" ? std::toupper(static_cast<unsigned char>(c)) : std::tolower(static_cast<unsigned char>(c)));
            }
            return ScalarValue::make_string(std::move(text));
        }
        if (fname == "length") {
            if (arg.type().id != TypeId::STRING) return ScalarValue::null(DataType(TypeId::FLOAT64));
            return ScalarValue::make_float64(static_cast<double>(arg.get<std::string>().size()));
        }
        return ScalarValue::null(DataType(TypeId::FLOAT64));
    }
    if (auto bin = std::dynamic_pointer_cast<sql::BinaryExpr>(expr)) {
        ScalarValue left = eval_select_expr(bin->left(), batch, row, stream);
        ScalarValue right = eval_select_expr(bin->right(), batch, row, stream);
        if (left.is_null() || right.is_null()) return ScalarValue::null(DataType(TypeId::FLOAT64));
        double a = left.as_double();
        double b = right.as_double();
        switch (bin->op()) {
            case sql::BinaryOp::Add: return ScalarValue::make_float64(a + b);
            case sql::BinaryOp::Subtract: return ScalarValue::make_float64(a - b);
            case sql::BinaryOp::Multiply: return ScalarValue::make_float64(a * b);
            case sql::BinaryOp::Divide:
                if (b == 0.0) return ScalarValue::null(DataType(TypeId::FLOAT64));
                return ScalarValue::make_float64(a / b);
            default: return ScalarValue::null(DataType(TypeId::FLOAT64));
        }
    }
    return ScalarValue::null(DataType(TypeId::FLOAT64));
}

// ProjectExecutor
ProjectExecutor::ProjectExecutor(std::shared_ptr<planner::PhysicalProject> plan, std::unique_ptr<PhysicalExecutor> child)
    : plan_(std::move(plan)), child_(std::move(child)) {}

void ProjectExecutor::open(ExecutionContext& ctx) {
    if (child_) child_->open(ctx);
}

std::shared_ptr<storage::ColumnBatch> ProjectExecutor::next(ExecutionContext& ctx) {
    if (!child_) return nullptr;
    auto input_batch = child_->next(ctx);
    if (!input_batch || input_batch->num_rows() == 0) return nullptr;

    auto result_batch = std::make_shared<storage::ColumnBatch>(plan_->schema(), input_batch->num_rows());

    for (size_t i = 0; i < plan_->items().size(); ++i) {
        const auto& item = plan_->items()[i];
        if (auto col_ref = std::dynamic_pointer_cast<sql::ColumnRefExpr>(item.expr)) {
            if (col_ref->column_name() == "*") {
                return input_batch;
            }
            auto in_col = input_batch->column(col_ref->column_name());
            if (in_col) {
                result_batch->set_column(i, in_col);
            }
            continue;
        }
        auto out_col = result_batch->column(i);
        if (!out_col) continue;
        for (size_t row = 0; row < input_batch->num_rows(); ++row) {
            out_col->append_scalar(eval_select_expr(item.expr, *input_batch, row, ctx.stream()));
        }
    }
    return result_batch;
}

void ProjectExecutor::close(ExecutionContext& ctx) {
    if (child_) child_->close(ctx);
}

// HashJoinExecutor
HashJoinExecutor::HashJoinExecutor(std::shared_ptr<planner::PhysicalHashJoin> plan,
                                   std::unique_ptr<PhysicalExecutor> build_child,
                                   std::unique_ptr<PhysicalExecutor> probe_child)
    : plan_(std::move(plan)), build_child_(std::move(build_child)), probe_child_(std::move(probe_child)) {}

void HashJoinExecutor::open(ExecutionContext& ctx) {
    if (build_child_) build_child_->open(ctx);
    if (probe_child_) probe_child_->open(ctx);
    build_completed_ = false;
}

std::shared_ptr<storage::ColumnBatch> HashJoinExecutor::next(ExecutionContext& ctx) {
    if (!build_completed_) {
        // Ingest build table
        while (auto batch = build_child_->next(ctx)) {
            if (!build_table_data_) {
                build_table_data_ = batch;
            }
        }
        build_completed_ = true;
    }

    if (!build_table_data_ || build_table_data_->num_rows() == 0) return nullptr;

    auto probe_batch = probe_child_->next(ctx);
    if (!probe_batch || probe_batch->num_rows() == 0) return nullptr;

    // Join keys
    size_t num_build = build_table_data_->num_rows();
    size_t num_probe = probe_batch->num_rows();

    std::vector<uint32_t> out_build_ids(num_probe);
    std::vector<uint32_t> out_probe_ids(num_probe);
    uint32_t match_count = 0;

    auto build_col = build_table_data_->column(0);
    auto probe_col = probe_batch->column(0);

    if (build_col && probe_col && build_col->type().id == TypeId::INT32) {
        kernels::launch_hash_join<int32_t>(
            build_col->data<int32_t>(), num_build,
            probe_col->data<int32_t>(), num_probe,
            out_build_ids.data(), out_probe_ids.data(), &match_count, ctx.stream());
    }

    if (match_count == 0) return nullptr;

    // Construct joined batch
    auto res = std::make_shared<storage::ColumnBatch>(plan_->schema(), match_count);
    return res;
}

void HashJoinExecutor::close(ExecutionContext& ctx) {
    if (build_child_) build_child_->close(ctx);
    if (probe_child_) probe_child_->close(ctx);
    build_completed_ = false;
}

// AggregateExecutor
AggregateExecutor::AggregateExecutor(std::shared_ptr<planner::PhysicalAggregate> plan, std::unique_ptr<PhysicalExecutor> child)
    : plan_(std::move(plan)), child_(std::move(child)) {}

void AggregateExecutor::open(ExecutionContext& ctx) {
    if (child_) child_->open(ctx);
    emitted_ = false;
}

std::shared_ptr<storage::ColumnBatch> AggregateExecutor::next(ExecutionContext& ctx) {
    if (emitted_ || !child_) return nullptr;

    double accumulated_sum = 0.0;
    uint64_t accumulated_count = 0;
    size_t total_input_rows = 0;
    double extreme = 0.0;
    bool have_extreme = false;
    std::vector<std::shared_ptr<storage::ColumnBatch>> input_batches;

    auto start_time = std::chrono::high_resolution_clock::now();

    while (auto batch = child_->next(ctx)) {
        if (batch->num_rows() == 0) continue;
        total_input_rows += batch->num_rows();
        input_batches.push_back(batch);

        if (plan_->agg_exprs().empty()) continue;
        auto agg_func = plan_->agg_exprs()[0];

        // Evaluate aggregate argument column
        std::shared_ptr<storage::Column> col = nullptr;
        if (!agg_func->arguments().empty()) {
            if (auto col_ref = std::dynamic_pointer_cast<sql::ColumnRefExpr>(agg_func->arguments()[0])) {
                col = batch->column(col_ref->column_name());
            }
        }
        if (!col && batch->num_columns() > 0) {
            col = batch->column(0);
        }

        if (col) {
            double batch_sum = 0.0;
            uint64_t batch_count = 0;

            if (col->type().id == TypeId::FLOAT64) {
                kernels::launch_scalar_aggregate<double>(
                    col->data<double>(), col->null_bitmap(), batch->num_rows(),
                    &batch_sum, &batch_count, ctx.stream());
            } else if (col->type().id == TypeId::INT64) {
                kernels::launch_scalar_aggregate<int64_t>(
                    col->data<int64_t>(), col->null_bitmap(), batch->num_rows(),
                    &batch_sum, &batch_count, ctx.stream());
            } else if (col->type().id == TypeId::INT32) {
                kernels::launch_scalar_aggregate<int32_t>(
                    col->data<int32_t>(), col->null_bitmap(), batch->num_rows(),
                    &batch_sum, &batch_count, ctx.stream());
            }
            accumulated_sum += batch_sum;
            accumulated_count += batch_count;

            std::string extreme_name = agg_func->function_name();
            for (char& c : extreme_name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (extreme_name == "min" || extreme_name == "max") {
                if (col->is_on_device()) col->to_host(ctx.stream());
                for (size_t i = 0; i < batch->num_rows(); ++i) {
                    ScalarValue v = col->get_scalar(i);
                    if (v.is_null()) continue;
                    double d = v.as_double();
                    if (!have_extreme) {
                        extreme = d;
                        have_extreme = true;
                    } else if (extreme_name == "min" ? d < extreme : d > extreme) {
                        extreme = d;
                    }
                }
            }
        }
    }

    auto end_time = std::chrono::high_resolution_clock::now();
    double us = std::chrono::duration_cast<std::chrono::microseconds>(end_time - start_time).count();

    ctx.record_metric(OperatorMetrics{
        .operator_name = "PhysicalAggregate",
        .input_rows = total_input_rows,
        .output_rows = 1,
        .kernel_time_us = us,
        .memory_bytes_used = 128
    });

    if (!plan_->group_exprs().empty()) {
        struct AggState {
            double sum = 0.0;
            uint64_t count = 0;
            double extreme = 0.0;
            bool have_extreme = false;
        };
        struct GroupState {
            std::vector<ScalarValue> keys;
            std::vector<AggState> aggs;
        };
        std::vector<GroupState> groups;
        std::unordered_map<std::string, size_t> group_index;

        auto column_for = [](const std::shared_ptr<storage::ColumnBatch>& batch, const std::shared_ptr<sql::Expr>& expr) {
            if (auto col_ref = std::dynamic_pointer_cast<sql::ColumnRefExpr>(expr)) {
                return batch->column(col_ref->column_name());
            }
            return std::shared_ptr<storage::Column>{};
        };

        for (const auto& batch : input_batches) {
            for (size_t row = 0; row < batch->num_rows(); ++row) {
                std::vector<ScalarValue> keys;
                std::string key;
                for (const auto& group_expr : plan_->group_exprs()) {
                    auto col = column_for(batch, group_expr);
                    ScalarValue value = col ? col->get_scalar(row) : ScalarValue{};
                    keys.push_back(value);
                    key.push_back('\x1f');
                    key += value.is_null() ? std::string("\x00NULL") : value.to_string();
                }
                auto found = group_index.find(key);
                size_t idx;
                if (found == group_index.end()) {
                    idx = groups.size();
                    group_index.emplace(key, idx);
                    GroupState state;
                    state.keys = std::move(keys);
                    state.aggs.resize(plan_->agg_exprs().size());
                    groups.push_back(std::move(state));
                } else {
                    idx = found->second;
                }
                auto& state = groups[idx];
                for (size_t agg_idx = 0; agg_idx < plan_->agg_exprs().size(); ++agg_idx) {
                    auto agg_func = plan_->agg_exprs()[agg_idx];
                    auto& agg = state.aggs[agg_idx];
                    std::string fname = agg_func->function_name();
                    for (char& c : fname) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    bool count_star = agg_func->arguments().empty();
                    if (!count_star) {
                        if (auto col_ref = std::dynamic_pointer_cast<sql::ColumnRefExpr>(agg_func->arguments()[0])) {
                            if (col_ref->column_name() == "*") count_star = true;
                        }
                    }
                    ScalarValue value;
                    bool have_value = false;
                    if (!count_star && !agg_func->arguments().empty()) {
                        auto col = column_for(batch, agg_func->arguments()[0]);
                        if (col) {
                            value = col->get_scalar(row);
                            have_value = !value.is_null();
                        }
                    }
                    if (fname == "count") {
                        if (count_star || have_value) agg.count += 1;
                        continue;
                    }
                    if (!have_value) continue;
                    double d = value.as_double();
                    agg.sum += d;
                    agg.count += 1;
                    if (!agg.have_extreme) {
                        agg.extreme = d;
                        agg.have_extreme = true;
                    } else if (fname == "min" ? d < agg.extreme : d > agg.extreme) {
                        agg.extreme = d;
                    }
                }
            }
        }

        auto grouped = std::make_shared<storage::ColumnBatch>(plan_->schema(), 0);
        for (const auto& state : groups) {
            for (size_t key_idx = 0; key_idx < state.keys.size(); ++key_idx) {
                auto col = grouped->column(key_idx);
                if (!col) continue;
                if (state.keys[key_idx].is_null()) col->append_null();
                else col->append_scalar(ScalarValue::make_float64(state.keys[key_idx].as_double()));
            }
            for (size_t agg_idx = 0; agg_idx < plan_->agg_exprs().size(); ++agg_idx) {
                auto col = grouped->column(state.keys.size() + agg_idx);
                if (!col) continue;
                auto agg_func = plan_->agg_exprs()[agg_idx];
                std::string fname = agg_func->function_name();
                for (char& c : fname) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                const auto& agg = state.aggs[agg_idx];
                if (fname == "count") {
                    col->append_scalar(ScalarValue::make_float64(static_cast<double>(agg.count)));
                } else if (fname == "avg") {
                    double avg = agg.count > 0 ? (agg.sum / static_cast<double>(agg.count)) : 0.0;
                    col->append_scalar(ScalarValue::make_float64(avg));
                } else if (fname == "min" || fname == "max") {
                    if (agg.have_extreme) col->append_scalar(ScalarValue::make_float64(agg.extreme));
                    else col->append_null();
                } else {
                    col->append_scalar(ScalarValue::make_float64(agg.sum));
                }
            }
        }
        grouped->set_num_rows(groups.size());
        ctx.record_metric(OperatorMetrics{
            .operator_name = "PhysicalAggregate",
            .input_rows = total_input_rows,
            .output_rows = groups.size(),
            .kernel_time_us = us,
            .memory_bytes_used = 128
        });
        emitted_ = true;
        return grouped;
    }

    auto result_batch = std::make_shared<storage::ColumnBatch>(plan_->schema(), 1);
    if (plan_->group_exprs().empty() && plan_->agg_exprs().size() > 1) {
        for (size_t agg_idx = 0; agg_idx < plan_->agg_exprs().size(); ++agg_idx) {
            auto agg_func = plan_->agg_exprs()[agg_idx];
            double sum = 0.0;
            uint64_t count = 0;
            double extreme = 0.0;
            bool have_extreme = false;
            std::string extreme_name = agg_func->function_name();
            for (char& c : extreme_name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            for (const auto& batch : input_batches) {
                std::shared_ptr<storage::Column> col = nullptr;
                if (!agg_func->arguments().empty()) {
                    if (auto col_ref = std::dynamic_pointer_cast<sql::ColumnRefExpr>(agg_func->arguments()[0])) {
                        col = batch->column(col_ref->column_name());
                    }
                }
                if (!col && batch->num_columns() > 0) col = batch->column(0);
                if (!col) continue;
                double batch_sum = 0.0;
                uint64_t batch_count = 0;
                if (col->type().id == TypeId::FLOAT64) {
                    kernels::launch_scalar_aggregate<double>(
                        col->data<double>(), col->null_bitmap(), batch->num_rows(),
                        &batch_sum, &batch_count, ctx.stream());
                } else if (col->type().id == TypeId::INT64) {
                    kernels::launch_scalar_aggregate<int64_t>(
                        col->data<int64_t>(), col->null_bitmap(), batch->num_rows(),
                        &batch_sum, &batch_count, ctx.stream());
                } else if (col->type().id == TypeId::INT32) {
                    kernels::launch_scalar_aggregate<int32_t>(
                        col->data<int32_t>(), col->null_bitmap(), batch->num_rows(),
                        &batch_sum, &batch_count, ctx.stream());
                }
                sum += batch_sum;
                count += batch_count;
                if (extreme_name == "min" || extreme_name == "max") {
                    if (col->is_on_device()) col->to_host(ctx.stream());
                    for (size_t i = 0; i < batch->num_rows(); ++i) {
                        ScalarValue v = col->get_scalar(i);
                        if (v.is_null()) continue;
                        double d = v.as_double();
                        if (!have_extreme) {
                            extreme = d;
                            have_extreme = true;
                        } else if (extreme_name == "min" ? d < extreme : d > extreme) {
                            extreme = d;
                        }
                    }
                }
            }
            if (!result_batch->column(agg_idx)) continue;
            std::string fname = agg_func->function_name();
            for (char& c : fname) c = std::tolower(c);
            if (fname == "count") {
                result_batch->column(agg_idx)->append_scalar(ScalarValue::make_float64(static_cast<double>(count)));
            } else if (fname == "avg") {
                double avg = count > 0 ? (sum / static_cast<double>(count)) : 0.0;
                result_batch->column(agg_idx)->append_scalar(ScalarValue::make_float64(avg));
            } else if (fname == "min" || fname == "max") {
                if (have_extreme) {
                    result_batch->column(agg_idx)->append_scalar(ScalarValue::make_float64(extreme));
                } else {
                    result_batch->column(agg_idx)->append_null();
                }
            } else {
                result_batch->column(agg_idx)->append_scalar(ScalarValue::make_float64(sum));
            }
        }
        emitted_ = true;
        return result_batch;
    }
    if (!plan_->agg_exprs().empty() && result_batch->column(0)) {
        std::string fname = plan_->agg_exprs()[0]->function_name();
        for (char& c : fname) c = std::tolower(c);
        if (fname == "count") {
            result_batch->column(0)->append_scalar(ScalarValue::make_float64(static_cast<double>(accumulated_count)));
        } else if (fname == "avg") {
            double avg = accumulated_count > 0 ? (accumulated_sum / static_cast<double>(accumulated_count)) : 0.0;
            result_batch->column(0)->append_scalar(ScalarValue::make_float64(avg));
        } else if (fname == "min" || fname == "max") {
            if (have_extreme) {
                result_batch->column(0)->append_scalar(ScalarValue::make_float64(extreme));
            } else {
                result_batch->column(0)->append_null();
            }
        } else {
            result_batch->column(0)->append_scalar(ScalarValue::make_float64(accumulated_sum));
        }
    }

    emitted_ = true;
    return result_batch;
}

void AggregateExecutor::close(ExecutionContext& ctx) {
    if (child_) child_->close(ctx);
    emitted_ = false;
}

// SortExecutor
SortExecutor::SortExecutor(std::shared_ptr<planner::PhysicalSort> plan, std::unique_ptr<PhysicalExecutor> child)
    : plan_(std::move(plan)), child_(std::move(child)) {}

void SortExecutor::open(ExecutionContext& ctx) {
    if (child_) child_->open(ctx);
    emitted_ = false;
}

std::shared_ptr<storage::ColumnBatch> SortExecutor::next(ExecutionContext& ctx) {
    if (emitted_ || !child_) return nullptr;

    // Collect all batches. Later batches used to be dropped, which lost rows
    // whenever the input arrived in more than one batch.
    std::shared_ptr<storage::ColumnBatch> full_batch = nullptr;
    std::vector<std::shared_ptr<storage::ColumnBatch>> batches;
    while (auto b = child_->next(ctx)) {
        if (b->num_rows() == 0) continue;
        batches.push_back(b);
    }
    if (!batches.empty()) {
        full_batch = batches[0];
        if (batches.size() > 1) {
            size_t total = 0;
            for (const auto& b : batches) total += b->num_rows();
            auto combined = std::make_shared<storage::ColumnBatch>(batches[0]->schema(), 0);
            for (size_t c = 0; c < batches[0]->num_columns(); ++c) {
                for (const auto& b : batches) {
                    auto src = b->column(c);
                    if (!src) continue;
                    if (src->is_on_device()) src->to_host(ctx.stream());
                    for (size_t i = 0; i < b->num_rows(); ++i) {
                        ScalarValue v = src->get_scalar(i);
                        if (v.is_null()) combined->column(c)->append_null();
                        else combined->column(c)->append_scalar(v);
                    }
                }
            }
            combined->set_num_rows(total);
            full_batch = combined;
        }
    }

    if (!full_batch || full_batch->num_rows() == 0) return nullptr;

    if (!plan_->order_by().empty()) {
        auto item = plan_->order_by()[0];
        if (auto col_ref = std::dynamic_pointer_cast<sql::ColumnRefExpr>(item.expr)) {
            auto sort_col = full_batch->column(col_ref->column_name());
            if (sort_col) {
                if (sort_col->is_on_device()) sort_col->to_host(ctx.stream());
                std::vector<uint32_t> row_indices(full_batch->num_rows());
                for (size_t i = 0; i < row_indices.size(); ++i) row_indices[i] = static_cast<uint32_t>(i);

                const bool ascending = item.ascending;
                std::stable_sort(row_indices.begin(), row_indices.end(), [&](uint32_t a, uint32_t b) {
                    ScalarValue va = sort_col->get_scalar(a);
                    ScalarValue vb = sort_col->get_scalar(b);
                    if (va.is_null() || vb.is_null()) {
                        if (va.is_null() && vb.is_null()) return false;
                        return vb.is_null();
                    }
                    double da = va.as_double();
                    double db = vb.as_double();
                    return ascending ? da < db : da > db;
                });

                full_batch = full_batch->filter(row_indices.data(), row_indices.size(), ctx.stream());
            }
        }
    }

    emitted_ = true;
    return full_batch;
}

void SortExecutor::close(ExecutionContext& ctx) {
    if (child_) child_->close(ctx);
    emitted_ = false;
}

// LimitExecutor
LimitExecutor::LimitExecutor(std::shared_ptr<planner::PhysicalLimit> plan, std::unique_ptr<PhysicalExecutor> child)
    : plan_(std::move(plan)), child_(std::move(child)) {}

void LimitExecutor::open(ExecutionContext& ctx) {
    if (child_) child_->open(ctx);
    rows_emitted_ = 0;
}

std::shared_ptr<storage::ColumnBatch> LimitExecutor::next(ExecutionContext& ctx) {
    if (!child_ || (plan_->limit() >= 0 && rows_emitted_ >= static_cast<size_t>(plan_->limit()))) {
        return nullptr;
    }
    const size_t offset = plan_->offset() > 0 ? static_cast<size_t>(plan_->offset()) : 0;
    std::shared_ptr<storage::ColumnBatch> batch;
    while (true) {
        batch = child_->next(ctx);
        if (!batch) return nullptr;
        if (rows_skipped_ >= offset) break;
        size_t remaining = offset - rows_skipped_;
        if (batch->num_rows() <= remaining) {
            rows_skipped_ += batch->num_rows();
            continue;
        }
        size_t keep = batch->num_rows() - remaining;
        std::vector<uint32_t> ids(keep);
        for (size_t i = 0; i < keep; ++i) ids[i] = static_cast<uint32_t>(remaining + i);
        batch = batch->filter(ids.data(), keep, ctx.stream());
        rows_skipped_ = offset;
        break;
    }

    if (plan_->limit() >= 0) {
        size_t allowed = static_cast<size_t>(plan_->limit()) - rows_emitted_;
        if (batch->num_rows() > allowed) {
            std::vector<uint32_t> ids(allowed);
            for (size_t i = 0; i < allowed; ++i) ids[i] = static_cast<uint32_t>(i);
            batch = batch->filter(ids.data(), allowed, ctx.stream());
        }
    }

    rows_emitted_ += batch->num_rows();
    return batch;
}

void LimitExecutor::close(ExecutionContext& ctx) {
    if (child_) child_->close(ctx);
    rows_emitted_ = 0;
    rows_skipped_ = 0;
}

// FusedPipelineExecutor
FusedPipelineExecutor::FusedPipelineExecutor(std::shared_ptr<planner::PhysicalFusedPipeline> plan, storage::Catalog& catalog)
    : plan_(std::move(plan)), catalog_(catalog) {}

void FusedPipelineExecutor::open([[maybe_unused]] ExecutionContext& ctx) {
    table_ = catalog_.get_table(plan_->table_name());
    executed_ = false;
}

std::shared_ptr<storage::ColumnBatch> FusedPipelineExecutor::next(ExecutionContext& ctx) {
    if (executed_ || !table_) return nullptr;

    double total_sum = 0.0;
    uint64_t total_count = 0;
    size_t total_rows = 0;

    auto start_time = std::chrono::high_resolution_clock::now();

    for (const auto& batch : table_->batches()) {
        total_rows += batch->num_rows();
        auto filter_col = batch->column(plan_->filter_col());
        auto col_a = batch->column(plan_->col_a());
        auto col_b = plan_->col_b().empty() ? nullptr : batch->column(plan_->col_b());

        if (filter_col && col_a) {
            double batch_sum = 0.0;
            uint64_t batch_count = 0;
            const double* b_ptr = col_b ? col_b->data<double>() : nullptr;

            if (filter_col->type().id == TypeId::INT32) {
                kernels::launch_fused_filter_project_sum<int32_t, double>(
                    filter_col->data<int32_t>(),
                    static_cast<int32_t>(plan_->filter_literal().as_int64()),
                    plan_->filter_op(),
                    col_a->data<double>(),
                    b_ptr,
                    batch->num_rows(),
                    &batch_sum,
                    &batch_count,
                    ctx.stream());
            } else if (filter_col->type().id == TypeId::FLOAT64) {
                kernels::launch_fused_filter_project_sum<double, double>(
                    filter_col->data<double>(),
                    plan_->filter_literal().as_double(),
                    plan_->filter_op(),
                    col_a->data<double>(),
                    b_ptr,
                    batch->num_rows(),
                    &batch_sum,
                    &batch_count,
                    ctx.stream());
            }

            total_sum += batch_sum;
            total_count += batch_count;
        }
    }

    auto end_time = std::chrono::high_resolution_clock::now();
    double us = std::chrono::duration_cast<std::chrono::microseconds>(end_time - start_time).count();

    ctx.record_metric(OperatorMetrics{
        .operator_name = "PhysicalFusedPipeline",
        .input_rows = total_rows,
        .output_rows = 1,
        .kernel_time_us = us,
        .memory_bytes_used = 128
    });

    auto res = std::make_shared<storage::ColumnBatch>(plan_->schema(), 1);
    if (res->column(0)) {
        res->column(0)->append_scalar(ScalarValue::make_float64(total_sum));
    }

    executed_ = true;
    return res;
}

void FusedPipelineExecutor::close([[maybe_unused]] ExecutionContext& ctx) {
    executed_ = false;
}

std::unique_ptr<PhysicalExecutor> create_executor(
    const std::shared_ptr<planner::PhysicalOperator>& plan,
    storage::Catalog& catalog)
{
    if (!plan) return nullptr;

    switch (plan->op_type()) {
        case planner::PhysicalOpType::Scan: {
            auto scan = std::dynamic_pointer_cast<planner::PhysicalScan>(plan);
            return std::make_unique<ScanExecutor>(scan, catalog);
        }
        case planner::PhysicalOpType::Filter: {
            auto filter = std::dynamic_pointer_cast<planner::PhysicalFilter>(plan);
            auto child = create_executor(filter->children()[0], catalog);
            return std::make_unique<FilterExecutor>(filter, std::move(child));
        }
        case planner::PhysicalOpType::Project: {
            auto proj = std::dynamic_pointer_cast<planner::PhysicalProject>(plan);
            auto child = create_executor(proj->children()[0], catalog);
            return std::make_unique<ProjectExecutor>(proj, std::move(child));
        }
        case planner::PhysicalOpType::HashJoin: {
            auto join = std::dynamic_pointer_cast<planner::PhysicalHashJoin>(plan);
            auto left = create_executor(join->children()[0], catalog);
            auto right = create_executor(join->children()[1], catalog);
            return std::make_unique<HashJoinExecutor>(join, std::move(left), std::move(right));
        }
        case planner::PhysicalOpType::Aggregate: {
            auto agg = std::dynamic_pointer_cast<planner::PhysicalAggregate>(plan);
            auto child = create_executor(agg->children()[0], catalog);
            return std::make_unique<AggregateExecutor>(agg, std::move(child));
        }
        case planner::PhysicalOpType::Sort: {
            auto sort = std::dynamic_pointer_cast<planner::PhysicalSort>(plan);
            auto child = create_executor(sort->children()[0], catalog);
            return std::make_unique<SortExecutor>(sort, std::move(child));
        }
        case planner::PhysicalOpType::Limit: {
            auto limit = std::dynamic_pointer_cast<planner::PhysicalLimit>(plan);
            auto child = create_executor(limit->children()[0], catalog);
            return std::make_unique<LimitExecutor>(limit, std::move(child));
        }
        case planner::PhysicalOpType::FusedPipeline: {
            auto fused = std::dynamic_pointer_cast<planner::PhysicalFusedPipeline>(plan);
            return std::make_unique<FusedPipelineExecutor>(fused, catalog);
        }
        default:
            return nullptr;
    }
}

} // namespace onyx::execution
