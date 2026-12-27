#include <cmath>
#include "onyx/execution/operator.hpp"
#include "onyx/kernels/kernel_launchers.hpp"
#include "onyx/common/error.hpp"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <string>
#include <unordered_map>
#include <unordered_set>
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


ScalarValue eval_select_expr(const std::shared_ptr<sql::Expr>& expr, const storage::ColumnBatch& batch, size_t row, cudaStream_t stream);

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
        std::string fname = func->function_name();
        for (char& c : fname) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if ((fname == "upper" || fname == "lower" || fname == "length") && !func->arguments().empty()) {
            EvalValue arg = eval_value(func->arguments()[0], batch, row, stream);
            if (!arg.ok) return out;
            out.ok = true;
            if (arg.is_null) {
                out.is_null = true;
                return out;
            }
            if (fname == "length") {
                if (!arg.is_string) return EvalValue{};
                out.number = static_cast<double>(arg.text.size());
                return out;
            }
            if (!arg.is_string) return EvalValue{};
            out.is_string = true;
            out.text = arg.text;
            for (char& c : out.text) {
                c = static_cast<char>(fname == "upper" ? std::toupper(static_cast<unsigned char>(c)) : std::tolower(static_cast<unsigned char>(c)));
            }
            return out;
        }
        ScalarValue value = eval_select_expr(expr, batch, row, stream);
        out.ok = true;
        if (value.is_null()) {
            out.is_null = true;
            return out;
        }
        if (value.type().id == TypeId::STRING) {
            out.is_string = true;
            out.text = value.get<std::string>();
        } else {
            out.number = value.as_double();
        }
        return out;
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
    if (auto bin = std::dynamic_pointer_cast<sql::BinaryExpr>(expr)) {
        if (bin->op() == sql::BinaryOp::Concat) {
            ScalarValue value = eval_select_expr(expr, batch, row, stream);
            out.ok = true;
            if (value.is_null()) {
                out.is_null = true;
                return out;
            }
            out.is_string = true;
            out.text = value.get<std::string>();
            return out;
        }
        if (bin->op() == sql::BinaryOp::Add || bin->op() == sql::BinaryOp::Subtract ||
            bin->op() == sql::BinaryOp::Multiply || bin->op() == sql::BinaryOp::Divide) {
            EvalValue left = eval_value(bin->left(), batch, row, stream);
            EvalValue right = eval_value(bin->right(), batch, row, stream);
            if (!left.ok || !right.ok) return out;
            out.ok = true;
            if (left.is_null || right.is_null) {
                out.is_null = true;
                return out;
            }
            if (left.is_string || right.is_string) return EvalValue{};
            switch (bin->op()) {
                case sql::BinaryOp::Add: out.number = left.number + right.number; break;
                case sql::BinaryOp::Subtract: out.number = left.number - right.number; break;
                case sql::BinaryOp::Multiply: out.number = left.number * right.number; break;
                case sql::BinaryOp::Divide:
                    if (right.number == 0.0) out.is_null = true;
                    else out.number = left.number / right.number;
                    break;
                default: break;
            }
            return out;
        }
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
        ScalarValue value = eval_select_expr(expr, batch, row, stream);
        if (value.is_null()) return Truth::Unknown;
        if (value.type().id == TypeId::STRING) {
            supported = false;
            return Truth::Unknown;
        }
        if (value.type().id == TypeId::BOOLEAN) {
            return value.get<bool>() ? Truth::True : Truth::False;
        }
        return value.as_double() != 0.0 ? Truth::True : Truth::False;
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
    if (bin->op() == sql::BinaryOp::Like || bin->op() == sql::BinaryOp::NotLike) {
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
        bool matched = prev[pattern.size()];
        if (bin->op() == sql::BinaryOp::NotLike) matched = !matched;
        return matched ? Truth::True : Truth::False;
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
            if (simple->op() == sql::BinaryOp::Like || simple->op() == sql::BinaryOp::NotLike) scalar_filter = true;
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
    if (auto case_expr = std::dynamic_pointer_cast<sql::CaseExpr>(expr)) {
        for (const auto& branch : case_expr->branches()) {
            ScalarValue condition = eval_select_expr(branch.first, batch, row, stream);
            if (!condition.is_null() && condition.as_double() != 0.0) {
                return eval_select_expr(branch.second, batch, row, stream);
            }
        }
        if (case_expr->else_expr()) {
            return eval_select_expr(case_expr->else_expr(), batch, row, stream);
        }
        return ScalarValue::null(DataType(TypeId::FLOAT64));
    }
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
        if (fname == "count" || fname == "sum" || fname == "avg" || fname == "min" || fname == "max") {
            auto col = batch.column(func->function_name());
            if (!col) col = batch.column(fname);
            if (col) {
                if (col->is_on_device()) col->to_host(stream);
                return col->get_scalar(row);
            }
        }
        if (fname == "pi" && func->arguments().empty()) {
            return ScalarValue::make_float64(3.14159265358979323846);
        }
        if (func->arguments().empty()) return ScalarValue::null(DataType(TypeId::FLOAT64));
        if (fname == "ifnull") {
            if (func->arguments().size() < 2) return ScalarValue::null(DataType(TypeId::FLOAT64));
            ScalarValue first = eval_select_expr(func->arguments()[0], batch, row, stream);
            if (!first.is_null()) return first;
            return eval_select_expr(func->arguments()[1], batch, row, stream);
        }
        if (fname == "coalesce") {
            for (const auto& argument : func->arguments()) {
                ScalarValue value = eval_select_expr(argument, batch, row, stream);
                if (!value.is_null()) return value;
            }
            return ScalarValue::null(DataType(TypeId::STRING));
        }
        if (fname == "concat") {
            std::string out;
            for (const auto& argument : func->arguments()) {
                ScalarValue value = eval_select_expr(argument, batch, row, stream);
                if (value.is_null()) return ScalarValue::null(DataType(TypeId::STRING));
                if (value.type().id == TypeId::STRING) out += value.get<std::string>();
                else out += std::to_string(value.as_double());
            }
            return ScalarValue::make_string(std::move(out));
        }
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
        if (fname == "abs") {
            return ScalarValue::make_float64(std::fabs(arg.as_double()));
        }
        if (fname == "round") {
            if (func->arguments().size() >= 2) {
                ScalarValue digits_value = eval_select_expr(func->arguments()[1], batch, row, stream);
                if (digits_value.is_null()) return ScalarValue::null(DataType(TypeId::FLOAT64));
                double scale = std::pow(10.0, digits_value.as_double());
                return ScalarValue::make_float64(std::round(arg.as_double() * scale) / scale);
            }
            return ScalarValue::make_float64(std::round(arg.as_double()));
        }
        if (fname == "trunc" || fname == "truncate") {
            double value = arg.as_double();
            if (fname == "truncate" && func->arguments().size() >= 2) {
                ScalarValue digits_value = eval_select_expr(func->arguments()[1], batch, row, stream);
                if (digits_value.is_null()) return ScalarValue::null(DataType(TypeId::FLOAT64));
                double digits = digits_value.as_double();
                double scale = std::pow(10.0, digits);
                return ScalarValue::make_float64(std::trunc(value * scale) / scale);
            }
            return ScalarValue::make_float64(std::trunc(value));
        }
        if (fname == "replace") {
            if (arg.type().id != TypeId::STRING || func->arguments().size() < 3) {
                return ScalarValue::null(DataType(TypeId::STRING));
            }
            ScalarValue from_value = eval_select_expr(func->arguments()[1], batch, row, stream);
            ScalarValue to_value = eval_select_expr(func->arguments()[2], batch, row, stream);
            if (from_value.is_null() || to_value.is_null()) return ScalarValue::null(DataType(TypeId::STRING));
            if (from_value.type().id != TypeId::STRING || to_value.type().id != TypeId::STRING) {
                return ScalarValue::null(DataType(TypeId::STRING));
            }
            std::string text = arg.get<std::string>();
            const std::string& from = from_value.get<std::string>();
            const std::string& to = to_value.get<std::string>();
            if (!from.empty()) {
                size_t pos = 0;
                while ((pos = text.find(from, pos)) != std::string::npos) {
                    text.replace(pos, from.size(), to);
                    pos += to.size();
                }
            }
            return ScalarValue::make_string(std::move(text));
        }
        if (fname == "trim" || fname == "ltrim" || fname == "rtrim") {
            if (arg.type().id != TypeId::STRING) return ScalarValue::null(DataType(TypeId::STRING));
            std::string text = arg.get<std::string>();
            auto not_space = [](unsigned char c) { return !std::isspace(c); };
            if (fname != "rtrim") {
                text.erase(text.begin(), std::find_if(text.begin(), text.end(), not_space));
            }
            if (fname != "ltrim") {
                text.erase(std::find_if(text.rbegin(), text.rend(), not_space).base(), text.end());
            }
            return ScalarValue::make_string(std::move(text));
        }
        if (fname == "ceil" || fname == "ceiling") {
            return ScalarValue::make_float64(std::ceil(arg.as_double()));
        }
        if (fname == "floor") {
            return ScalarValue::make_float64(std::floor(arg.as_double()));
        }
        if (fname == "nullif") {
            if (func->arguments().size() < 2) return ScalarValue::null(DataType(TypeId::FLOAT64));
            ScalarValue other = eval_select_expr(func->arguments()[1], batch, row, stream);
            if (other.is_null()) return arg;
            if (arg.type().id == TypeId::STRING || other.type().id == TypeId::STRING) {
                if (arg.type().id == TypeId::STRING && other.type().id == TypeId::STRING &&
                    arg.get<std::string>() == other.get<std::string>()) {
                    return ScalarValue::null(arg.type());
                }
                return arg;
            }
            if (arg.as_double() == other.as_double()) return ScalarValue::null(arg.type());
            return arg;
        }
        if (fname == "reverse") {
            if (arg.type().id != TypeId::STRING) return ScalarValue::null(DataType(TypeId::STRING));
            std::string text = arg.get<std::string>();
            std::reverse(text.begin(), text.end());
            return ScalarValue::make_string(std::move(text));
        }
        if (fname == "right") {
            if (arg.type().id != TypeId::STRING || func->arguments().size() < 2) {
                return ScalarValue::null(DataType(TypeId::STRING));
            }
            ScalarValue count_value = eval_select_expr(func->arguments()[1], batch, row, stream);
            if (count_value.is_null()) return ScalarValue::null(DataType(TypeId::STRING));
            const std::string& text = arg.get<std::string>();
            long count = static_cast<long>(count_value.as_double());
            if (count <= 0) return ScalarValue::make_string("");
            size_t n = static_cast<size_t>(count);
            if (n > text.size()) n = text.size();
            return ScalarValue::make_string(text.substr(text.size() - n));
        }
        if (fname == "sqrt") {
            double value = arg.as_double();
            if (value < 0.0) return ScalarValue::null(DataType(TypeId::FLOAT64));
            return ScalarValue::make_float64(std::sqrt(value));
        }
        if (fname == "power" || fname == "pow") {
            if (func->arguments().size() < 2) return ScalarValue::null(DataType(TypeId::FLOAT64));
            ScalarValue exponent = eval_select_expr(func->arguments()[1], batch, row, stream);
            if (exponent.is_null()) return ScalarValue::null(DataType(TypeId::FLOAT64));
            return ScalarValue::make_float64(std::pow(arg.as_double(), exponent.as_double()));
        }
        if (fname == "left") {
            if (arg.type().id != TypeId::STRING || func->arguments().size() < 2) {
                return ScalarValue::null(DataType(TypeId::STRING));
            }
            ScalarValue count_value = eval_select_expr(func->arguments()[1], batch, row, stream);
            if (count_value.is_null()) return ScalarValue::null(DataType(TypeId::STRING));
            const std::string& text = arg.get<std::string>();
            long count = static_cast<long>(count_value.as_double());
            if (count <= 0) return ScalarValue::make_string("");
            size_t n = static_cast<size_t>(count);
            if (n > text.size()) n = text.size();
            return ScalarValue::make_string(text.substr(0, n));
        }
        if (fname == "exp") {
            return ScalarValue::make_float64(std::exp(arg.as_double()));
        }
        if (fname == "ln") {
            double value = arg.as_double();
            if (value <= 0.0) return ScalarValue::null(DataType(TypeId::FLOAT64));
            return ScalarValue::make_float64(std::log(value));
        }
        if (fname == "cot") {
            double tangent = std::tan(arg.as_double());
            if (tangent == 0.0) return ScalarValue::null(DataType(TypeId::FLOAT64));
            return ScalarValue::make_float64(1.0 / tangent);
        }
        if (fname == "log10") {
            double value = arg.as_double();
            if (value <= 0.0) return ScalarValue::null(DataType(TypeId::FLOAT64));
            return ScalarValue::make_float64(std::log10(value));
        }
        if (fname == "log2") {
            double value = arg.as_double();
            if (value <= 0.0) return ScalarValue::null(DataType(TypeId::FLOAT64));
            return ScalarValue::make_float64(std::log2(value));
        }
        if (fname == "cbrt") {
            return ScalarValue::make_float64(std::cbrt(arg.as_double()));
        }
        if (fname == "degrees") {
            return ScalarValue::make_float64(arg.as_double() * 180.0 / 3.14159265358979323846);
        }
        if (fname == "radians") {
            return ScalarValue::make_float64(arg.as_double() * 3.14159265358979323846 / 180.0);
        }
        if (fname == "asin") {
            double value = arg.as_double();
            if (value < -1.0 || value > 1.0) return ScalarValue::null(DataType(TypeId::FLOAT64));
            return ScalarValue::make_float64(std::asin(value));
        }
        if (fname == "acos") {
            double value = arg.as_double();
            if (value < -1.0 || value > 1.0) return ScalarValue::null(DataType(TypeId::FLOAT64));
            return ScalarValue::make_float64(std::acos(value));
        }
        if (fname == "atan") {
            return ScalarValue::make_float64(std::atan(arg.as_double()));
        }
        if (fname == "atan2") {
            if (func->arguments().size() < 2) return ScalarValue::null(DataType(TypeId::FLOAT64));
            ScalarValue other = eval_select_expr(func->arguments()[1], batch, row, stream);
            if (other.is_null()) return ScalarValue::null(DataType(TypeId::FLOAT64));
            return ScalarValue::make_float64(std::atan2(arg.as_double(), other.as_double()));
        }
        if (fname == "sin") {
            return ScalarValue::make_float64(std::sin(arg.as_double()));
        }
        if (fname == "cos") {
            return ScalarValue::make_float64(std::cos(arg.as_double()));
        }
        if (fname == "tan") {
            return ScalarValue::make_float64(std::tan(arg.as_double()));
        }
        if (fname == "char_length" || fname == "character_length") {
            if (arg.type().id != TypeId::STRING) return ScalarValue::null(DataType(TypeId::FLOAT64));
            return ScalarValue::make_float64(static_cast<double>(arg.get<std::string>().size()));
        }
        if (fname == "instr") {
            if (arg.type().id != TypeId::STRING || func->arguments().size() < 2) {
                return ScalarValue::null(DataType(TypeId::FLOAT64));
            }
            ScalarValue needle = eval_select_expr(func->arguments()[1], batch, row, stream);
            if (needle.is_null() || needle.type().id != TypeId::STRING) return ScalarValue::null(DataType(TypeId::FLOAT64));
            size_t pos = arg.get<std::string>().find(needle.get<std::string>());
            if (pos == std::string::npos) return ScalarValue::make_float64(0.0);
            return ScalarValue::make_float64(static_cast<double>(pos + 1));
        }
        if (fname == "repeat") {
            if (arg.type().id != TypeId::STRING || func->arguments().size() < 2) {
                return ScalarValue::null(DataType(TypeId::STRING));
            }
            ScalarValue count_value = eval_select_expr(func->arguments()[1], batch, row, stream);
            if (count_value.is_null()) return ScalarValue::null(DataType(TypeId::STRING));
            long count = static_cast<long>(count_value.as_double());
            if (count <= 0) return ScalarValue::make_string("");
            std::string text = arg.get<std::string>();
            std::string out;
            for (long i = 0; i < count; ++i) out += text;
            return ScalarValue::make_string(std::move(out));
        }
        if (fname == "lpad" || fname == "rpad") {
            if (arg.type().id != TypeId::STRING || func->arguments().size() < 2) {
                return ScalarValue::null(DataType(TypeId::STRING));
            }
            ScalarValue width_value = eval_select_expr(func->arguments()[1], batch, row, stream);
            if (width_value.is_null()) return ScalarValue::null(DataType(TypeId::STRING));
            long width = static_cast<long>(width_value.as_double());
            std::string text = arg.get<std::string>();
            std::string fill = " ";
            if (func->arguments().size() >= 3) {
                ScalarValue fill_value = eval_select_expr(func->arguments()[2], batch, row, stream);
                if (fill_value.is_null() || fill_value.type().id != TypeId::STRING) return ScalarValue::null(DataType(TypeId::STRING));
                fill = fill_value.get<std::string>();
            }
            if (width < 0) return ScalarValue::make_string("");
            size_t target = static_cast<size_t>(width);
            if (text.size() >= target) return ScalarValue::make_string(text.substr(0, target));
            if (fill.empty()) return ScalarValue::make_string(text);
            std::string pad;
            while (pad.size() < target - text.size()) pad += fill;
            pad.resize(target - text.size());
            if (fname == "lpad") return ScalarValue::make_string(pad + text);
            return ScalarValue::make_string(text + pad);
        }
        if (fname == "greatest" || fname == "least") {
            double best = arg.as_double();
            for (size_t i = 1; i < func->arguments().size(); ++i) {
                ScalarValue value = eval_select_expr(func->arguments()[i], batch, row, stream);
                if (value.is_null()) return ScalarValue::null(DataType(TypeId::FLOAT64));
                double current = value.as_double();
                if (fname == "greatest" ? current > best : current < best) best = current;
            }
            return ScalarValue::make_float64(best);
        }
        if (fname == "sign") {
            double value = arg.as_double();
            double signed_value = value > 0.0 ? 1.0 : (value < 0.0 ? -1.0 : 0.0);
            return ScalarValue::make_float64(signed_value);
        }
        if (fname == "mod") {
            if (func->arguments().size() < 2) return ScalarValue::null(DataType(TypeId::FLOAT64));
            ScalarValue divisor = eval_select_expr(func->arguments()[1], batch, row, stream);
            if (divisor.is_null()) return ScalarValue::null(DataType(TypeId::FLOAT64));
            double d = divisor.as_double();
            if (d == 0.0) return ScalarValue::null(DataType(TypeId::FLOAT64));
            return ScalarValue::make_float64(std::fmod(arg.as_double(), d));
        }
        if (fname == "length") {
            if (arg.type().id != TypeId::STRING) return ScalarValue::null(DataType(TypeId::FLOAT64));
            return ScalarValue::make_float64(static_cast<double>(arg.get<std::string>().size()));
        }
        if (fname == "substr" || fname == "substring") {
            if (arg.type().id != TypeId::STRING || func->arguments().size() < 2) {
                return ScalarValue::null(DataType(TypeId::STRING));
            }
            ScalarValue start_value = eval_select_expr(func->arguments()[1], batch, row, stream);
            if (start_value.is_null()) return ScalarValue::null(DataType(TypeId::STRING));
            const std::string& text = arg.get<std::string>();
            long start = static_cast<long>(start_value.as_double());
            if (start < 1) start = 1;
            size_t offset = static_cast<size_t>(start - 1);
            if (offset > text.size()) offset = text.size();
            size_t count = text.size() - offset;
            if (func->arguments().size() >= 3) {
                ScalarValue length_value = eval_select_expr(func->arguments()[2], batch, row, stream);
                if (length_value.is_null()) return ScalarValue::null(DataType(TypeId::STRING));
                long length = static_cast<long>(length_value.as_double());
                if (length < 0) return ScalarValue::make_string("");
                count = std::min(count, static_cast<size_t>(length));
            }
            return ScalarValue::make_string(text.substr(offset, count));
        }
        if (fname == "count" || fname == "sum" || fname == "avg" || fname == "min" || fname == "max") {
            auto col = batch.column(func->function_name());
            if (!col) {
                std::string upper = func->function_name();
                for (char& c : upper) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                col = batch.column(upper);
            }
            if (!col) col = batch.column(fname);
            if (col) {
                if (col->is_on_device()) col->to_host(stream);
                return col->get_scalar(row);
            }
        }
        return ScalarValue::null(DataType(TypeId::FLOAT64));
    }
    if (auto bin = std::dynamic_pointer_cast<sql::BinaryExpr>(expr)) {
        ScalarValue left = eval_select_expr(bin->left(), batch, row, stream);
        ScalarValue right = eval_select_expr(bin->right(), batch, row, stream);
        if (bin->op() == sql::BinaryOp::Concat) {
            if (left.is_null() || right.is_null()) return ScalarValue::null(DataType(TypeId::STRING));
            auto text_of = [](const ScalarValue& value) {
                if (value.type().id == TypeId::STRING) return value.get<std::string>();
                return std::to_string(value.as_double());
            };
            return ScalarValue::make_string(text_of(left) + text_of(right));
        }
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
            case sql::BinaryOp::Equal:
            case sql::BinaryOp::NotEqual:
            case sql::BinaryOp::LessThan:
            case sql::BinaryOp::LessThanOrEqual:
            case sql::BinaryOp::GreaterThan:
            case sql::BinaryOp::GreaterThanOrEqual: {
                bool result = false;
                if (left.type().id == TypeId::STRING || right.type().id == TypeId::STRING) {
                    if (left.type().id != TypeId::STRING || right.type().id != TypeId::STRING) {
                        return ScalarValue::null(DataType(TypeId::BOOLEAN));
                    }
                    const std::string& sa = left.get<std::string>();
                    const std::string& sb = right.get<std::string>();
                    switch (bin->op()) {
                        case sql::BinaryOp::Equal: result = sa == sb; break;
                        case sql::BinaryOp::NotEqual: result = sa != sb; break;
                        case sql::BinaryOp::LessThan: result = sa < sb; break;
                        case sql::BinaryOp::LessThanOrEqual: result = sa <= sb; break;
                        case sql::BinaryOp::GreaterThan: result = sa > sb; break;
                        case sql::BinaryOp::GreaterThanOrEqual: result = sa >= sb; break;
                        default: break;
                    }
                } else {
                    switch (bin->op()) {
                        case sql::BinaryOp::Equal: result = a == b; break;
                        case sql::BinaryOp::NotEqual: result = a != b; break;
                        case sql::BinaryOp::LessThan: result = a < b; break;
                        case sql::BinaryOp::LessThanOrEqual: result = a <= b; break;
                        case sql::BinaryOp::GreaterThan: result = a > b; break;
                        case sql::BinaryOp::GreaterThanOrEqual: result = a >= b; break;
                        default: break;
                    }
                }
                return ScalarValue::make_bool(result);
            }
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
            std::shared_ptr<storage::Column> in_col;
            if (!col_ref->table_name().empty()) {
                in_col = input_batch->column(col_ref->table_name() + "." + col_ref->column_name());
            }
            if (!in_col) in_col = input_batch->column(col_ref->column_name());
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

namespace {

std::string scan_table_name(const std::shared_ptr<planner::PhysicalOperator>& op) {
    if (!op) return "";
    if (op->op_type() == planner::PhysicalOpType::Scan) {
        auto scan = std::dynamic_pointer_cast<planner::PhysicalScan>(op);
        if (scan) return scan->qualifier();
    }
    if (!op->children().empty()) return scan_table_name(op->children()[0]);
    return "";
}

std::shared_ptr<storage::ColumnBatch> concat_batches(
    const std::vector<std::shared_ptr<storage::ColumnBatch>>& batches) {
    if (batches.empty()) return nullptr;
    if (batches.size() == 1) return batches[0];
    size_t rows = 0;
    for (const auto& batch : batches) rows += batch ? batch->num_rows() : 0;
    auto schema = batches[0]->schema();
    auto out = std::make_shared<storage::ColumnBatch>(schema, rows);
    for (size_t c = 0; c < schema->num_fields(); ++c) {
        auto dest = out->column(c);
        for (const auto& batch : batches) {
            if (!batch) continue;
            auto src = batch->column(c);
            if (!src) continue;
            for (size_t r = 0; r < batch->num_rows(); ++r) {
                dest->append_scalar(src->get_scalar(r));
            }
        }
    }
    out->set_num_rows(rows);
    return out;
}

bool join_keys_equal(const ScalarValue& left, const ScalarValue& right) {
    if (left.is_null() || right.is_null()) return false;
    if (left.type().id == TypeId::STRING || right.type().id == TypeId::STRING) {
        if (left.type().id != TypeId::STRING || right.type().id != TypeId::STRING) return false;
        return left.get<std::string>() == right.get<std::string>();
    }
    return left.as_double() == right.as_double();
}

std::shared_ptr<storage::Column> resolve_join_column(
    const storage::ColumnBatch& batch,
    const sql::ColumnRefExpr& ref) {
    if (!ref.table_name().empty()) {
        auto qualified = batch.column(ref.table_name() + "." + ref.column_name());
        if (qualified) return qualified;
    }
    return batch.column(ref.column_name());
}

} // namespace

std::shared_ptr<storage::ColumnBatch> HashJoinExecutor::next(ExecutionContext& ctx) {
    if (!build_completed_) {
        std::vector<std::shared_ptr<storage::ColumnBatch>> build_batches;
        while (auto batch = build_child_->next(ctx)) {
            if (batch->num_rows() > 0) build_batches.push_back(batch);
        }
        build_table_data_ = concat_batches(build_batches);
        build_completed_ = true;

        std::vector<std::shared_ptr<storage::ColumnBatch>> probe_batches;
        while (auto batch = probe_child_->next(ctx)) {
            if (batch->num_rows() > 0) probe_batches.push_back(batch);
        }
        probe_table_data_ = concat_batches(probe_batches);
        emitted_join_ = false;
    }

    if (emitted_join_) return nullptr;
    emitted_join_ = true;

    if (!build_table_data_ || build_table_data_->num_rows() == 0) return nullptr;
    if (!probe_table_data_ || probe_table_data_->num_rows() == 0) {
        if (!plan_->is_left_join()) return nullptr;
    }

    auto condition = std::dynamic_pointer_cast<sql::BinaryExpr>(plan_->on_condition());
    if (!condition || condition->op() != sql::BinaryOp::Equal) return nullptr;
    auto left_ref = std::dynamic_pointer_cast<sql::ColumnRefExpr>(condition->left());
    auto right_ref = std::dynamic_pointer_cast<sql::ColumnRefExpr>(condition->right());
    if (!left_ref || !right_ref) return nullptr;

    auto left_key = resolve_join_column(*build_table_data_, *left_ref);
    auto right_key = probe_table_data_ ? resolve_join_column(*probe_table_data_, *right_ref) : nullptr;
    if (!left_key || (probe_table_data_ && !right_key)) {
        left_key = resolve_join_column(*build_table_data_, *right_ref);
        right_key = probe_table_data_ ? resolve_join_column(*probe_table_data_, *left_ref) : nullptr;
    }
    if (!left_key) return nullptr;

    std::string left_table = scan_table_name(plan_->children().empty() ? nullptr : plan_->children()[0]);
    std::string right_table = scan_table_name(plan_->children().size() > 1 ? plan_->children()[1] : nullptr);

    std::vector<storage::Field> fields;
    for (size_t c = 0; c < build_table_data_->num_columns(); ++c) {
        auto src = build_table_data_->column(c);
        std::string name = build_table_data_->schema()->field(c).name;
        if (!left_table.empty() && name.find('.') == std::string::npos) name = left_table + "." + name;
        fields.push_back(storage::Field{name, src ? src->type() : DataType(TypeId::FLOAT64), true});
    }
    size_t right_cols = probe_table_data_ ? probe_table_data_->num_columns() : (plan_->children().size() > 1 && plan_->children()[1]->schema() ? plan_->children()[1]->schema()->num_fields() : 0);
    for (size_t c = 0; c < right_cols; ++c) {
        std::string name;
        DataType type(TypeId::FLOAT64);
        if (probe_table_data_) {
            auto src = probe_table_data_->column(c);
            name = probe_table_data_->schema()->field(c).name;
            if (src) type = src->type();
        } else if (plan_->children().size() > 1 && plan_->children()[1]->schema()) {
            name = plan_->children()[1]->schema()->field(c).name;
            type = plan_->children()[1]->schema()->field(c).type;
        }
        if (!right_table.empty() && name.find('.') == std::string::npos) name = right_table + "." + name;
        fields.push_back(storage::Field{name, type, true});
    }
    auto out_schema = std::make_shared<storage::Schema>(std::move(fields));
    auto out = std::make_shared<storage::ColumnBatch>(out_schema, 0);

    size_t left_width = build_table_data_->num_columns();
    size_t matches = 0;
    size_t probe_rows = probe_table_data_ ? probe_table_data_->num_rows() : 0;
    for (size_t i = 0; i < build_table_data_->num_rows(); ++i) {
        bool matched = false;
        ScalarValue left_value = left_key->get_scalar(i);
        for (size_t j = 0; j < probe_rows; ++j) {
            if (!right_key) break;
            if (!join_keys_equal(left_value, right_key->get_scalar(j))) continue;
            matched = true;
            for (size_t c = 0; c < left_width; ++c) {
                out->column(c)->append_scalar(build_table_data_->column(c)->get_scalar(i));
            }
            for (size_t c = 0; c < right_cols; ++c) {
                out->column(left_width + c)->append_scalar(probe_table_data_->column(c)->get_scalar(j));
            }
            matches++;
        }
        if (!matched && plan_->is_left_join()) {
            for (size_t c = 0; c < left_width; ++c) {
                out->column(c)->append_scalar(build_table_data_->column(c)->get_scalar(i));
            }
            for (size_t c = 0; c < right_cols; ++c) {
                out->column(left_width + c)->append_null();
            }
            matches++;
        }
    }

    if (matches == 0) return nullptr;
    out->set_num_rows(matches);
    return out;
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
    std::string extreme_text;
    bool have_extreme_text = false;
    std::vector<std::shared_ptr<storage::ColumnBatch>> input_batches;

    auto start_time = std::chrono::high_resolution_clock::now();

    while (auto batch = child_->next(ctx)) {
        if (batch->num_rows() == 0) continue;
        total_input_rows += batch->num_rows();
        input_batches.push_back(batch);

        if (plan_->agg_exprs().empty()) continue;
        auto agg_func = plan_->agg_exprs()[0];

        bool count_star = agg_func->arguments().empty();
        if (!count_star) {
            if (auto col_ref = std::dynamic_pointer_cast<sql::ColumnRefExpr>(agg_func->arguments()[0])) {
                if (col_ref->column_name() == "*") count_star = true;
            }
        }
        std::string first_name = agg_func->function_name();
        for (char& c : first_name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (count_star && first_name == "count") {
            accumulated_count += batch->num_rows();
            continue;
        }

        bool argument_is_column = false;
        if (!agg_func->arguments().empty()) {
            argument_is_column = std::dynamic_pointer_cast<sql::ColumnRefExpr>(agg_func->arguments()[0]) != nullptr;
        }
        if (!count_star && !agg_func->arguments().empty() && !argument_is_column) {
            std::string extreme_name = first_name;
            for (size_t i = 0; i < batch->num_rows(); ++i) {
                ScalarValue v = eval_select_expr(agg_func->arguments()[0], *batch, i, ctx.stream());
                if (v.is_null()) continue;
                accumulated_count += 1;
                if (v.type().id == TypeId::STRING) {
                    std::string text = v.get<std::string>();
                    if (!have_extreme_text) {
                        extreme_text = std::move(text);
                        have_extreme_text = true;
                    } else if (extreme_name == "min" ? text < extreme_text : text > extreme_text) {
                        extreme_text = std::move(text);
                    }
                    continue;
                }
                double d = v.as_double();
                accumulated_sum += d;
                if (!have_extreme) {
                    extreme = d;
                    have_extreme = true;
                } else if (extreme_name == "min" ? d < extreme : d > extreme) {
                    extreme = d;
                }
            }
            continue;
        }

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
            } else if (col->type().id == TypeId::STRING) {
                if (col->is_on_device()) col->to_host(ctx.stream());
                for (size_t i = 0; i < batch->num_rows(); ++i) {
                    if (!col->get_scalar(i).is_null()) batch_count += 1;
                }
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
                    if (col->type().id == TypeId::STRING) {
                        std::string text = v.get<std::string>();
                        if (!have_extreme_text) {
                            extreme_text = std::move(text);
                            have_extreme_text = true;
                        } else if (extreme_name == "min" ? text < extreme_text : text > extreme_text) {
                            extreme_text = std::move(text);
                        }
                        continue;
                    }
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
            std::string extreme_text;
            bool have_extreme_text = false;
            std::unordered_set<std::string> distinct_values;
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
                    if (!col && group_expr && !std::dynamic_pointer_cast<sql::ColumnRefExpr>(group_expr)) {
                        value = eval_select_expr(group_expr, *batch, row, ctx.stream());
                    }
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
                        } else if (!std::dynamic_pointer_cast<sql::ColumnRefExpr>(agg_func->arguments()[0])) {
                            value = eval_select_expr(agg_func->arguments()[0], *batch, row, ctx.stream());
                            have_value = !value.is_null();
                        }
                    }
                    if (fname == "count") {
                        if (agg_func->distinct()) {
                            if (have_value) {
                                agg.distinct_values.insert(value.type().id == TypeId::STRING
                                    ? "s:" + value.get<std::string>()
                                    : "n:" + std::to_string(value.as_double()));
                            }
                        } else if (count_star || have_value) {
                            agg.count += 1;
                        }
                        continue;
                    }
                    if (!have_value) continue;
                    if (value.type().id == TypeId::STRING) {
                        std::string text = value.get<std::string>();
                        if (!agg.have_extreme_text) {
                            agg.extreme_text = std::move(text);
                            agg.have_extreme_text = true;
                        } else if (fname == "min" ? text < agg.extreme_text : text > agg.extreme_text) {
                            agg.extreme_text = std::move(text);
                        }
                        continue;
                    }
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
                else col->append_scalar(state.keys[key_idx]);
            }
            for (size_t agg_idx = 0; agg_idx < plan_->agg_exprs().size(); ++agg_idx) {
                auto col = grouped->column(state.keys.size() + agg_idx);
                if (!col) continue;
                auto agg_func = plan_->agg_exprs()[agg_idx];
                std::string fname = agg_func->function_name();
                for (char& c : fname) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                const auto& agg = state.aggs[agg_idx];
                if (fname == "count") {
                    double count_value = agg_func->distinct()
                        ? static_cast<double>(agg.distinct_values.size())
                        : static_cast<double>(agg.count);
                    col->append_scalar(ScalarValue::make_float64(count_value));
                } else if (fname == "avg") {
                    double avg = agg.count > 0 ? (agg.sum / static_cast<double>(agg.count)) : 0.0;
                    col->append_scalar(ScalarValue::make_float64(avg));
                } else if (fname == "min" || fname == "max") {
                    if (col->type().id == TypeId::STRING) {
                        if (agg.have_extreme_text) col->append_scalar(ScalarValue::make_string(agg.extreme_text));
                        else col->append_null();
                    } else if (agg.have_extreme) col->append_scalar(ScalarValue::make_float64(agg.extreme));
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
            std::string extreme_text;
            bool have_extreme_text = false;
            std::string extreme_name = agg_func->function_name();
            for (char& c : extreme_name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            for (const auto& batch : input_batches) {
                bool count_star = agg_func->arguments().empty();
                if (!count_star) {
                    if (auto col_ref = std::dynamic_pointer_cast<sql::ColumnRefExpr>(agg_func->arguments()[0])) {
                        if (col_ref->column_name() == "*") count_star = true;
                    }
                }
                std::string agg_name = agg_func->function_name();
                for (char& c : agg_name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (count_star && agg_name == "count") {
                    count += batch->num_rows();
                    continue;
                }
                bool argument_is_column = !agg_func->arguments().empty() &&
                    std::dynamic_pointer_cast<sql::ColumnRefExpr>(agg_func->arguments()[0]) != nullptr;
                if (!agg_func->arguments().empty() && !argument_is_column) {
                    for (size_t i = 0; i < batch->num_rows(); ++i) {
                        ScalarValue v = eval_select_expr(agg_func->arguments()[0], *batch, i, ctx.stream());
                        if (v.is_null()) continue;
                        count += 1;
                        if (v.type().id != TypeId::STRING) sum += v.as_double();
                        if (extreme_name == "min" || extreme_name == "max") {
                            if (v.type().id == TypeId::STRING) {
                                std::string text = v.get<std::string>();
                                if (!have_extreme_text) {
                                    extreme_text = std::move(text);
                                    have_extreme_text = true;
                                } else if (extreme_name == "min" ? text < extreme_text : text > extreme_text) {
                                    extreme_text = std::move(text);
                                }
                            } else {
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
                    continue;
                }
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
                } else if (col->type().id == TypeId::STRING) {
                    if (col->is_on_device()) col->to_host(ctx.stream());
                    for (size_t i = 0; i < batch->num_rows(); ++i) {
                        if (!col->get_scalar(i).is_null()) batch_count += 1;
                    }
                }
                sum += batch_sum;
                count += batch_count;
                if (extreme_name == "min" || extreme_name == "max") {
                    if (col->is_on_device()) col->to_host(ctx.stream());
                    for (size_t i = 0; i < batch->num_rows(); ++i) {
                        ScalarValue v = col->get_scalar(i);
                        if (v.is_null()) continue;
                        if (col->type().id == TypeId::STRING) {
                            std::string text = v.get<std::string>();
                            if (!have_extreme_text) {
                                extreme_text = std::move(text);
                                have_extreme_text = true;
                            } else if (extreme_name == "min" ? text < extreme_text : text > extreme_text) {
                                extreme_text = std::move(text);
                            }
                            continue;
                        }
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
            if (fname == "count" && agg_func->distinct()) {
                std::unordered_set<std::string> distinct_values;
                for (const auto& batch : input_batches) {
                    std::shared_ptr<storage::Column> dcol = nullptr;
                    if (!agg_func->arguments().empty()) {
                        if (auto col_ref = std::dynamic_pointer_cast<sql::ColumnRefExpr>(agg_func->arguments()[0])) {
                            dcol = batch->column(col_ref->column_name());
                        }
                    }
                    if (!dcol) continue;
                    if (dcol->is_on_device()) dcol->to_host(ctx.stream());
                    for (size_t i = 0; i < batch->num_rows(); ++i) {
                        ScalarValue value = dcol->get_scalar(i);
                        if (value.is_null()) continue;
                        distinct_values.insert(value.type().id == TypeId::STRING
                            ? "s:" + value.get<std::string>()
                            : "n:" + std::to_string(value.as_double()));
                    }
                }
                result_batch->column(agg_idx)->append_scalar(
                    ScalarValue::make_float64(static_cast<double>(distinct_values.size())));
            } else if (fname == "count") {
                result_batch->column(agg_idx)->append_scalar(ScalarValue::make_float64(static_cast<double>(count)));
            } else if (fname == "avg") {
                double avg = count > 0 ? (sum / static_cast<double>(count)) : 0.0;
                result_batch->column(agg_idx)->append_scalar(ScalarValue::make_float64(avg));
            } else if (fname == "min" || fname == "max") {
                auto out = result_batch->column(agg_idx);
                if (out->type().id == TypeId::STRING) {
                    if (have_extreme_text) out->append_scalar(ScalarValue::make_string(extreme_text));
                    else out->append_null();
                } else if (have_extreme) {
                    out->append_scalar(ScalarValue::make_float64(extreme));
                } else {
                    out->append_null();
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
        if (fname == "count" && plan_->agg_exprs()[0]->distinct()) {
            std::unordered_set<std::string> distinct_values;
            auto agg_func = plan_->agg_exprs()[0];
            for (const auto& batch : input_batches) {
                std::shared_ptr<storage::Column> col = nullptr;
                if (!agg_func->arguments().empty()) {
                    if (auto col_ref = std::dynamic_pointer_cast<sql::ColumnRefExpr>(agg_func->arguments()[0])) {
                        col = batch->column(col_ref->column_name());
                    }
                }
                if (!col) continue;
                if (col->is_on_device()) col->to_host(ctx.stream());
                for (size_t i = 0; i < batch->num_rows(); ++i) {
                    ScalarValue value = col->get_scalar(i);
                    if (value.is_null()) continue;
                    distinct_values.insert(value.type().id == TypeId::STRING
                        ? "s:" + value.get<std::string>()
                        : "n:" + std::to_string(value.as_double()));
                }
            }
            result_batch->column(0)->append_scalar(
                ScalarValue::make_float64(static_cast<double>(distinct_values.size())));
        } else if (fname == "count") {
            result_batch->column(0)->append_scalar(ScalarValue::make_float64(static_cast<double>(accumulated_count)));
        } else if (fname == "avg") {
            double avg = accumulated_count > 0 ? (accumulated_sum / static_cast<double>(accumulated_count)) : 0.0;
            result_batch->column(0)->append_scalar(ScalarValue::make_float64(avg));
        } else if (fname == "min" || fname == "max") {
            auto out = result_batch->column(0);
            if (out->type().id == TypeId::STRING) {
                if (have_extreme_text) out->append_scalar(ScalarValue::make_string(extreme_text));
                else out->append_null();
            } else if (have_extreme) {
                out->append_scalar(ScalarValue::make_float64(extreme));
            } else {
                out->append_null();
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
        std::vector<uint32_t> row_indices(full_batch->num_rows());
        for (size_t i = 0; i < row_indices.size(); ++i) row_indices[i] = static_cast<uint32_t>(i);

        std::stable_sort(row_indices.begin(), row_indices.end(), [&](uint32_t a, uint32_t b) {
            for (const auto& item : plan_->order_by()) {
                ScalarValue va = eval_select_expr(item.expr, *full_batch, a, ctx.stream());
                ScalarValue vb = eval_select_expr(item.expr, *full_batch, b, ctx.stream());
                if (va.is_null() || vb.is_null()) {
                    if (va.is_null() && vb.is_null()) continue;
                    return vb.is_null();
                }
                if (va.type().id == TypeId::STRING || vb.type().id == TypeId::STRING) {
                    if (va.type().id != TypeId::STRING || vb.type().id != TypeId::STRING) continue;
                    const std::string& sa = va.get<std::string>();
                    const std::string& sb = vb.get<std::string>();
                    if (sa == sb) continue;
                    return item.ascending ? sa < sb : sa > sb;
                }
                double da = va.as_double();
                double db = vb.as_double();
                if (da == db) continue;
                return item.ascending ? da < db : da > db;
            }
            return false;
        });

        full_batch = full_batch->filter(row_indices.data(), row_indices.size(), ctx.stream());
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
