#include "onyx/planner/logical_plan.hpp"
#include "onyx/common/error.hpp"
#include <sstream>
#include <cctype>

namespace onyx::planner {

static bool is_aggregate_name(std::string fname) {
    for (char& c : fname) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return fname == "count" || fname == "sum" || fname == "avg" || fname == "min" || fname == "max";
}

static std::shared_ptr<sql::Expr> rewrite_grouped_expr(
    const std::shared_ptr<sql::Expr>& expr,
    const std::shared_ptr<storage::Schema>& schema,
    const std::vector<std::shared_ptr<sql::Expr>>& group_by = {}) {
    if (!expr) return expr;
    for (size_t i = 0; i < group_by.size(); ++i) {
        if (!group_by[i] || std::dynamic_pointer_cast<sql::ColumnRefExpr>(group_by[i])) continue;
        if (group_by[i]->to_string() == expr->to_string()) {
            return std::make_shared<sql::ColumnRefExpr>("group_" + std::to_string(i));
        }
    }
    if (auto col = std::dynamic_pointer_cast<sql::ColumnRefExpr>(expr)) {
        if (col->column_name() == "*") return expr;
        if (!schema || schema->find_field_idx(col->column_name()) < 0) {
            throw PlannerException("column " + col->column_name() + " must appear in GROUP BY or an aggregate");
        }
        return expr;
    }
    if (auto func = std::dynamic_pointer_cast<sql::FunctionCallExpr>(expr)) {
        if (is_aggregate_name(func->function_name())) {
            if (!schema || schema->find_field_idx(func->function_name()) < 0) {
                throw PlannerException("aggregate " + func->function_name() + " is not available");
            }
            return std::make_shared<sql::ColumnRefExpr>(func->function_name());
        }
        std::vector<std::shared_ptr<sql::Expr>> args;
        for (const auto& arg : func->arguments()) {
            args.push_back(rewrite_grouped_expr(arg, schema, group_by));
        }
        return std::make_shared<sql::FunctionCallExpr>(func->function_name(), std::move(args), func->distinct());
    }
    if (auto bin = std::dynamic_pointer_cast<sql::BinaryExpr>(expr)) {
        return std::make_shared<sql::BinaryExpr>(
            rewrite_grouped_expr(bin->left(), schema, group_by),
            bin->op(),
            rewrite_grouped_expr(bin->right(), schema, group_by));
    }
    return expr;
}



static bool expr_yields_string(
    const std::shared_ptr<sql::Expr>& expr,
    const std::shared_ptr<storage::Schema>& schema) {
    if (!expr) return false;
    if (auto lit = std::dynamic_pointer_cast<sql::LiteralExpr>(expr)) {
        return lit->value().type().id == TypeId::STRING;
    }
    if (auto col = std::dynamic_pointer_cast<sql::ColumnRefExpr>(expr)) {
        if (!schema) return false;
        int idx = schema->find_field_idx(col->column_name());
        return idx >= 0 && schema->field(static_cast<size_t>(idx)).type.id == TypeId::STRING;
    }
    if (auto func = std::dynamic_pointer_cast<sql::FunctionCallExpr>(expr)) {
        std::string fname = func->function_name();
        for (char& c : fname) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return fname == "upper" || fname == "lower" || fname == "substr" || fname == "substring" ||
               fname == "trim" || fname == "ltrim" || fname == "rtrim" || fname == "replace" ||
               fname == "concat" || fname == "reverse" || fname == "right" || fname == "lpad" ||
               fname == "rpad" || fname == "repeat" || fname == "left";
    }
    if (auto bin = std::dynamic_pointer_cast<sql::BinaryExpr>(expr)) {
        if (bin->op() == sql::BinaryOp::Concat) return true;
    }
    if (auto case_expr = std::dynamic_pointer_cast<sql::CaseExpr>(expr)) {
        for (const auto& branch : case_expr->branches()) {
            if (expr_yields_string(branch.second, schema)) return true;
        }
        return expr_yields_string(case_expr->else_expr(), schema);
    }
    return false;
}

static void collect_nested_aggregates(
    const std::shared_ptr<sql::Expr>& expr,
    std::vector<std::shared_ptr<sql::FunctionCallExpr>>& aggs) {
    if (!expr) return;
    if (auto func = std::dynamic_pointer_cast<sql::FunctionCallExpr>(expr)) {
        if (is_aggregate_name(func->function_name())) {
            aggs.push_back(func);
            return;
        }
        for (const auto& arg : func->arguments()) collect_nested_aggregates(arg, aggs);
        return;
    }
    if (auto bin = std::dynamic_pointer_cast<sql::BinaryExpr>(expr)) {
        collect_nested_aggregates(bin->left(), aggs);
        collect_nested_aggregates(bin->right(), aggs);
    }
}

static std::shared_ptr<sql::Expr> replace_nested_aggregates(const std::shared_ptr<sql::Expr>& expr) {
    if (!expr) return expr;
    if (auto func = std::dynamic_pointer_cast<sql::FunctionCallExpr>(expr)) {
        if (is_aggregate_name(func->function_name())) {
            return std::make_shared<sql::ColumnRefExpr>(func->function_name());
        }
        std::vector<std::shared_ptr<sql::Expr>> args;
        for (const auto& arg : func->arguments()) args.push_back(replace_nested_aggregates(arg));
        return std::make_shared<sql::FunctionCallExpr>(func->function_name(), std::move(args), func->distinct());
    }
    if (auto bin = std::dynamic_pointer_cast<sql::BinaryExpr>(expr)) {
        return std::make_shared<sql::BinaryExpr>(
            replace_nested_aggregates(bin->left()),
            bin->op(),
            replace_nested_aggregates(bin->right()));
    }
    return expr;
}

static bool expr_contains_aggregate(const std::shared_ptr<sql::Expr>& expr) {
    std::vector<std::shared_ptr<sql::FunctionCallExpr>> found;
    collect_nested_aggregates(expr, found);
    return !found.empty();
}



static void collect_having_aggregates(
    const std::shared_ptr<sql::Expr>& expr,
    std::vector<std::shared_ptr<sql::FunctionCallExpr>>& aggs) {
    if (!expr) return;
    if (auto func = std::dynamic_pointer_cast<sql::FunctionCallExpr>(expr)) {
        if (is_aggregate_name(func->function_name())) {
            bool present = false;
            for (const auto& existing : aggs) {
                if (existing->to_string() == func->to_string()) present = true;
            }
            if (!present) aggs.push_back(func);
            return;
        }
        for (const auto& arg : func->arguments()) collect_having_aggregates(arg, aggs);
        return;
    }
    if (auto bin = std::dynamic_pointer_cast<sql::BinaryExpr>(expr)) {
        collect_having_aggregates(bin->left(), aggs);
        collect_having_aggregates(bin->right(), aggs);
    }
}


static std::shared_ptr<sql::Expr> replace_select_alias(
    const std::shared_ptr<sql::Expr>& expr,
    const std::vector<sql::SelectItem>& select_list) {
    if (!expr) return expr;
    if (auto col = std::dynamic_pointer_cast<sql::ColumnRefExpr>(expr)) {
        if (col->column_name() == "*") return expr;
        for (const auto& selected : select_list) {
            if (selected.alias.empty() || selected.alias != col->column_name()) continue;
            if (auto selected_col = std::dynamic_pointer_cast<sql::ColumnRefExpr>(selected.expr)) {
                return std::make_shared<sql::ColumnRefExpr>(selected_col->column_name(), selected_col->table_name());
            }
            if (auto func = std::dynamic_pointer_cast<sql::FunctionCallExpr>(selected.expr)) {
                std::string fname = func->function_name();
                std::string lower = fname;
                for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (is_aggregate_name(lower)) return std::make_shared<sql::ColumnRefExpr>(func->function_name());
            }
            return selected.expr;
        }
        return expr;
    }
    if (auto func = std::dynamic_pointer_cast<sql::FunctionCallExpr>(expr)) {
        std::vector<std::shared_ptr<sql::Expr>> args;
        for (const auto& arg : func->arguments()) args.push_back(replace_select_alias(arg, select_list));
        return std::make_shared<sql::FunctionCallExpr>(func->function_name(), std::move(args), func->distinct());
    }
    if (auto bin = std::dynamic_pointer_cast<sql::BinaryExpr>(expr)) {
        return std::make_shared<sql::BinaryExpr>(
            replace_select_alias(bin->left(), select_list),
            bin->op(),
            replace_select_alias(bin->right(), select_list));
    }
    if (auto is_null = std::dynamic_pointer_cast<sql::IsNullExpr>(expr)) {
        return std::make_shared<sql::IsNullExpr>(replace_select_alias(is_null->expr(), select_list), is_null->negated());
    }
    return expr;
}


struct KnownColumns {
    std::vector<std::pair<std::string, std::string>> qualified; // qualifier, column
    std::vector<std::string> columns;
    std::vector<std::string> aliases;
};

static void collect_column_refs(const std::shared_ptr<sql::Expr>& expr, std::vector<const sql::ColumnRefExpr*>& refs) {
    if (!expr) return;
    if (auto col = std::dynamic_pointer_cast<sql::ColumnRefExpr>(expr)) {
        refs.push_back(col.get());
        return;
    }
    if (auto func = std::dynamic_pointer_cast<sql::FunctionCallExpr>(expr)) {
        for (const auto& arg : func->arguments()) collect_column_refs(arg, refs);
        return;
    }
    if (auto bin = std::dynamic_pointer_cast<sql::BinaryExpr>(expr)) {
        collect_column_refs(bin->left(), refs);
        collect_column_refs(bin->right(), refs);
        return;
    }
    if (auto is_null = std::dynamic_pointer_cast<sql::IsNullExpr>(expr)) {
        collect_column_refs(is_null->expr(), refs);
        return;
    }
    if (auto case_expr = std::dynamic_pointer_cast<sql::CaseExpr>(expr)) {
        for (const auto& branch : case_expr->branches()) {
            collect_column_refs(branch.first, refs);
            collect_column_refs(branch.second, refs);
        }
        collect_column_refs(case_expr->else_expr(), refs);
    }
}

static bool known_column(const sql::ColumnRefExpr& ref, const KnownColumns& known, bool allow_select_alias) {
    if (ref.column_name() == "*") return true;
    if (!ref.table_name().empty()) {
        for (const auto& item : known.qualified) {
            if (item.first == ref.table_name() && item.second == ref.column_name()) return true;
        }
        return false;
    }
    for (const auto& name : known.columns) {
        if (name == ref.column_name()) return true;
    }
    if (allow_select_alias) {
        for (const auto& name : known.aliases) {
            if (name == ref.column_name()) return true;
        }
    }
    return false;
}

static void require_known_columns(
    const std::shared_ptr<sql::Expr>& expr,
    const KnownColumns& known,
    bool allow_select_alias) {
    std::vector<const sql::ColumnRefExpr*> refs;
    collect_column_refs(expr, refs);
    for (const auto* ref : refs) {
        if (!known_column(*ref, known, allow_select_alias)) {
            std::string name = ref->table_name().empty() ? ref->column_name() : ref->table_name() + "." + ref->column_name();
            throw PlannerException("unknown column: " + name);
        }
    }
}

static std::string make_indent(int indent) {
    return std::string(indent * 2, ' ');
}

std::string LogicalScan::to_string(int indent) const {
    std::ostringstream oss;
    oss << make_indent(indent) << "LogicalScan: table=" << table_name_ << " [";
    for (size_t i = 0; i < projected_columns_.size(); ++i) {
        if (i > 0) oss << ", ";
        oss << projected_columns_[i];
    }
    oss << "]\n";
    return oss.str();
}

std::string LogicalFilter::to_string(int indent) const {
    std::ostringstream oss;
    oss << make_indent(indent) << "LogicalFilter: " << predicate_->to_string() << "\n";
    if (!children_.empty()) {
        oss << children_[0]->to_string(indent + 1);
    }
    return oss.str();
}

std::string LogicalProject::to_string(int indent) const {
    std::ostringstream oss;
    oss << make_indent(indent) << "LogicalProject: [";
    for (size_t i = 0; i < items_.size(); ++i) {
        if (i > 0) oss << ", ";
        oss << items_[i].expr->to_string();
        if (!items_[i].alias.empty()) oss << " AS " << items_[i].alias;
    }
    oss << "]\n";
    if (!children_.empty()) {
        oss << children_[0]->to_string(indent + 1);
    }
    return oss.str();
}

std::shared_ptr<storage::Schema> LogicalJoin::schema() const noexcept {
    std::vector<storage::Field> fields;
    if (!children_.empty() && children_[0]->schema()) {
        for (const auto& f : children_[0]->schema()->fields()) fields.push_back(f);
    }
    if (children_.size() > 1 && children_[1]->schema()) {
        for (const auto& f : children_[1]->schema()->fields()) fields.push_back(f);
    }
    return std::make_shared<storage::Schema>(std::move(fields));
}

std::string LogicalJoin::to_string(int indent) const {
    std::ostringstream oss;
    oss << make_indent(indent) << "LogicalJoin: (" << (is_left_join_ ? "LEFT" : "INNER") << ") ON "
        << (on_condition_ ? on_condition_->to_string() : "true") << "\n";
    for (const auto& child : children_) {
        oss << child->to_string(indent + 1);
    }
    return oss.str();
}

std::string LogicalAggregate::to_string(int indent) const {
    std::ostringstream oss;
    oss << make_indent(indent) << "LogicalAggregate: groups=[";
    for (size_t i = 0; i < group_exprs_.size(); ++i) {
        if (i > 0) oss << ", ";
        oss << group_exprs_[i]->to_string();
    }
    oss << "] aggs=[";
    for (size_t i = 0; i < agg_exprs_.size(); ++i) {
        if (i > 0) oss << ", ";
        oss << agg_exprs_[i]->to_string();
    }
    oss << "]\n";
    if (!children_.empty()) {
        oss << children_[0]->to_string(indent + 1);
    }
    return oss.str();
}

std::string LogicalSort::to_string(int indent) const {
    std::ostringstream oss;
    oss << make_indent(indent) << "LogicalSort: [";
    for (size_t i = 0; i < order_by_.size(); ++i) {
        if (i > 0) oss << ", ";
        oss << order_by_[i].expr->to_string() << (order_by_[i].ascending ? " ASC" : " DESC");
    }
    oss << "]\n";
    if (!children_.empty()) {
        oss << children_[0]->to_string(indent + 1);
    }
    return oss.str();
}

std::string LogicalLimit::to_string(int indent) const {
    std::ostringstream oss;
    oss << make_indent(indent) << "LogicalLimit: limit=" << limit_ << " offset=" << offset_ << "\n";
    if (!children_.empty()) {
        oss << children_[0]->to_string(indent + 1);
    }
    return oss.str();
}

std::shared_ptr<LogicalOperator> LogicalPlanBuilder::build(
    const sql::SelectStatement& stmt,
    const storage::Catalog& catalog)
{
    if (stmt.from_table.empty()) {
        throw PlannerException("SELECT without FROM is not supported");
    }

    auto table = catalog.get_table(stmt.from_table);
    if (!table) {
        throw PlannerException("Table not found in catalog: " + stmt.from_table);
    }

    std::vector<std::string> all_cols;
    for (const auto& field : table->schema()->fields()) {
        all_cols.push_back(field.name);
    }

    std::shared_ptr<LogicalOperator> plan = std::make_shared<LogicalScan>(
        stmt.from_table, table->schema(), all_cols, stmt.from_alias);

    // JOIN
    for (const auto& j : stmt.joins) {
        auto right_table = catalog.get_table(j.table_name);
        if (!right_table) {
            throw PlannerException("Joined table not found: " + j.table_name);
        }
        std::vector<std::string> right_cols;
        for (const auto& f : right_table->schema()->fields()) right_cols.push_back(f.name);
        auto right_scan = std::make_shared<LogicalScan>(j.table_name, right_table->schema(), right_cols, j.table_alias);
        plan = std::make_shared<LogicalJoin>(plan, right_scan, j.on_condition, j.is_left);
    }

    KnownColumns known;
    auto add_table = [&](const std::string& table_name, const std::string& alias, const std::shared_ptr<storage::Schema>& schema) {
        std::string qualifier = alias.empty() ? table_name : alias;
        for (const auto& field : schema->fields()) {
            known.columns.push_back(field.name);
            known.qualified.push_back({qualifier, field.name});
            if (!alias.empty() && alias != table_name) known.qualified.push_back({table_name, field.name});
        }
    };
    add_table(stmt.from_table, stmt.from_alias, table->schema());
    for (const auto& j : stmt.joins) {
        auto joined = catalog.get_table(j.table_name);
        if (joined) add_table(j.table_name, j.table_alias, joined->schema());
    }
    for (const auto& item : stmt.select_list) {
        if (!item.alias.empty()) known.aliases.push_back(item.alias);
        require_known_columns(item.expr, known, false);
    }
    if (stmt.where_clause) require_known_columns(stmt.where_clause, known, false);
    std::vector<std::shared_ptr<sql::Expr>> group_by = stmt.group_by;
    for (auto& expr : group_by) {
        auto lit = std::dynamic_pointer_cast<sql::LiteralExpr>(expr);
        if (!lit || lit->value().is_null() || lit->value().type().id == TypeId::STRING) continue;
        double ordinal = lit->value().as_double();
        if (ordinal < 1 || ordinal != static_cast<double>(static_cast<int>(ordinal))) {
            throw PlannerException("GROUP BY position must be a positive integer");
        }
        size_t index = static_cast<size_t>(ordinal);
        if (index > stmt.select_list.size()) {
            throw PlannerException("GROUP BY position is not in the select list");
        }
        expr = stmt.select_list[index - 1].expr;
    }
    for (auto& expr : group_by) {
        auto col = std::dynamic_pointer_cast<sql::ColumnRefExpr>(expr);
        if (!col || col->column_name() == "*") continue;
        bool known_column = false;
        for (const auto& name : known.columns) {
            if (name == col->column_name()) known_column = true;
        }
        if (known_column) continue;
        for (const auto& item : stmt.select_list) {
            if (!item.alias.empty() && item.alias == col->column_name()) {
                expr = item.expr;
                break;
            }
        }
    }
    for (const auto& expr : group_by) require_known_columns(expr, known, false);
    for (const auto& j : stmt.joins) require_known_columns(j.on_condition, known, false);
    if (stmt.having_clause) require_known_columns(stmt.having_clause, known, true);
    for (const auto& item : stmt.order_by) {
        if (auto lit = std::dynamic_pointer_cast<sql::LiteralExpr>(item.expr)) continue;
        require_known_columns(item.expr, known, true);
    }

    // WHERE
    if (stmt.where_clause) {
        plan = std::make_shared<LogicalFilter>(plan, stmt.where_clause);
    }

    // AGGREGATION / GROUP BY
    bool has_aggregates = !group_by.empty();
    std::vector<std::shared_ptr<sql::FunctionCallExpr>> aggs;
    for (const auto& item : stmt.select_list) {
        if (auto func = std::dynamic_pointer_cast<sql::FunctionCallExpr>(item.expr)) {
            std::string fname = func->function_name();
            for (char& c : fname) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (fname == "count" || fname == "sum" || fname == "avg" || fname == "min" || fname == "max") {
                has_aggregates = true;
                aggs.push_back(func);
                continue;
            }
        }
        if (expr_contains_aggregate(item.expr)) {
            has_aggregates = true;
            collect_nested_aggregates(item.expr, aggs);
        }
    }

    if (stmt.having_clause) {
        collect_having_aggregates(stmt.having_clause, aggs);
        if (!aggs.empty()) has_aggregates = true;
    }

    if (has_aggregates) {
        std::vector<storage::Field> agg_fields;
        for (size_t i = 0; i < group_by.size(); ++i) {
            std::string name = "group_" + std::to_string(i);
            if (auto col = std::dynamic_pointer_cast<sql::ColumnRefExpr>(group_by[i])) {
                name = col->column_name();
            }
            TypeId key_type = TypeId::FLOAT64;
            if (plan && plan->schema()) {
                int idx = plan->schema()->find_field_idx(name);
                if (idx >= 0) key_type = plan->schema()->field(static_cast<size_t>(idx)).type.id;
                else if (expr_yields_string(group_by[i], plan->schema())) key_type = TypeId::STRING;
            }
            agg_fields.push_back(storage::Field{name, DataType(key_type)});
        }
        for (size_t i = 0; i < aggs.size(); ++i) {
            TypeId agg_type = TypeId::FLOAT64;
            std::string fname = aggs[i]->function_name();
            for (char& c : fname) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if ((fname == "min" || fname == "max") && !aggs[i]->arguments().empty() && plan && plan->schema()) {
                if (auto col = std::dynamic_pointer_cast<sql::ColumnRefExpr>(aggs[i]->arguments()[0])) {
                    int idx = plan->schema()->find_field_idx(col->column_name());
                    if (idx >= 0 && plan->schema()->field(static_cast<size_t>(idx)).type.id == TypeId::STRING) {
                        agg_type = TypeId::STRING;
                    }
                }
            }
            agg_fields.push_back(storage::Field{aggs[i]->function_name(), DataType(agg_type)});
        }
        plan = std::make_shared<LogicalAggregate>(
            plan, group_by, aggs, std::make_shared<storage::Schema>(std::move(agg_fields)));
        if (stmt.having_clause) {
            plan = std::make_shared<LogicalFilter>(plan, replace_select_alias(stmt.having_clause, stmt.select_list));
        }
    }

    bool project_after_sort = false;
    if (!has_aggregates) {
        bool order_key_missing = false;
        if (!stmt.order_by.empty()) {
            for (const auto& item : stmt.order_by) {
                auto col_ref = std::dynamic_pointer_cast<sql::ColumnRefExpr>(item.expr);
                if (!col_ref) continue;
                bool present = false;
                for (const auto& selected : stmt.select_list) {
                    if (auto selected_col = std::dynamic_pointer_cast<sql::ColumnRefExpr>(selected.expr)) {
                        if (selected_col->column_name() == "*") present = true;
                        if (selected_col->column_name() == col_ref->column_name()) present = true;
                    }
                    if (!selected.alias.empty() && selected.alias == col_ref->column_name()) present = true;
                }
                if (!present) order_key_missing = true;
            }
        }
        if (order_key_missing) {
            project_after_sort = true;
        } else {
            std::vector<storage::Field> proj_fields;
            for (const auto& item : stmt.select_list) {
                auto star = std::dynamic_pointer_cast<sql::ColumnRefExpr>(item.expr);
                if (star && star->column_name() == "*" && item.alias.empty() && plan && plan->schema()) {
                    for (const auto& field : plan->schema()->fields()) proj_fields.push_back(field);
                    continue;
                }
                std::string col_name = item.alias.empty() ? item.expr->to_string() : item.alias;
                TypeId projected = TypeId::FLOAT64;
                if (expr_yields_string(item.expr, plan ? plan->schema() : nullptr)) projected = TypeId::STRING;
                if (auto lit = std::dynamic_pointer_cast<sql::LiteralExpr>(item.expr)) {
                    if (lit->value().type().id == TypeId::STRING) projected = TypeId::STRING;
                }
                if (auto func = std::dynamic_pointer_cast<sql::FunctionCallExpr>(item.expr)) {
                    std::string fname = func->function_name();
                    for (char& c : fname) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    if (fname == "upper" || fname == "lower" || fname == "substr" || fname == "substring" || fname == "trim" || fname == "ltrim" || fname == "rtrim" || fname == "replace" || fname == "concat" || fname == "reverse" || fname == "right" || fname == "lpad" || fname == "rpad" || fname == "repeat" || fname == "left") projected = TypeId::STRING;
                    if (fname == "nullif" && !func->arguments().empty()) {
                        auto argument = func->arguments()[0];
                        if (auto lit = std::dynamic_pointer_cast<sql::LiteralExpr>(argument)) {
                            if (lit->value().type().id == TypeId::STRING) projected = TypeId::STRING;
                        }
                        if (auto col = std::dynamic_pointer_cast<sql::ColumnRefExpr>(argument)) {
                            if (plan && plan->schema()) {
                                int idx = plan->schema()->find_field_idx(col->column_name());
                                if (idx >= 0 && plan->schema()->field(static_cast<size_t>(idx)).type.id == TypeId::STRING) {
                                    projected = TypeId::STRING;
                                }
                            }
                        }
                    }
                    if (fname == "coalesce" || fname == "ifnull") {
                        for (const auto& argument : func->arguments()) {
                            if (auto lit = std::dynamic_pointer_cast<sql::LiteralExpr>(argument)) {
                                if (lit->value().type().id == TypeId::STRING) projected = TypeId::STRING;
                            }
                            if (auto col = std::dynamic_pointer_cast<sql::ColumnRefExpr>(argument)) {
                                if (plan && plan->schema()) {
                                    int idx = plan->schema()->find_field_idx(col->column_name());
                                    if (idx >= 0 && plan->schema()->field(static_cast<size_t>(idx)).type.id == TypeId::STRING) {
                                        projected = TypeId::STRING;
                                    }
                                }
                            }
                        }
                    }
                }
                if (auto bin = std::dynamic_pointer_cast<sql::BinaryExpr>(item.expr)) {
                    if (bin->op() == sql::BinaryOp::Concat) projected = TypeId::STRING;
                    switch (bin->op()) {
                        case sql::BinaryOp::Equal:
                        case sql::BinaryOp::NotEqual:
                        case sql::BinaryOp::LessThan:
                        case sql::BinaryOp::LessThanOrEqual:
                        case sql::BinaryOp::GreaterThan:
                        case sql::BinaryOp::GreaterThanOrEqual:
                            projected = TypeId::BOOLEAN;
                            break;
                        default:
                            break;
                    }
                }
                proj_fields.push_back(storage::Field{col_name, DataType(projected)});
            }
            plan = std::make_shared<LogicalProject>(
                plan, stmt.select_list, std::make_shared<storage::Schema>(std::move(proj_fields)));
        }
    }

    // ORDER BY
    std::vector<sql::OrderByItem> order_by = stmt.order_by;
    if (!order_by.empty()) {
        struct SelectOutput {
            std::shared_ptr<sql::Expr> expr;
            std::string name;
        };
        std::vector<SelectOutput> outputs;
        for (const auto& item : stmt.select_list) {
            auto star = std::dynamic_pointer_cast<sql::ColumnRefExpr>(item.expr);
            if (star && star->column_name() == "*" && item.alias.empty()) {
                if (plan && plan->schema()) {
                    for (const auto& field : plan->schema()->fields()) {
                        outputs.push_back(SelectOutput{
                            std::make_shared<sql::ColumnRefExpr>(field.name), field.name});
                    }
                }
                continue;
            }
            std::string name = item.alias.empty() ? item.expr->to_string() : item.alias;
            if (has_aggregates) {
                if (auto col = std::dynamic_pointer_cast<sql::ColumnRefExpr>(item.expr)) {
                    name = item.alias.empty() ? col->column_name() : item.alias;
                    if (plan && plan->schema() && plan->schema()->find_field_idx(name) < 0) {
                        name = col->column_name();
                    }
                } else if (auto func = std::dynamic_pointer_cast<sql::FunctionCallExpr>(item.expr)) {
                    name = item.alias.empty() ? func->function_name() : item.alias;
                    if (plan && plan->schema() && plan->schema()->find_field_idx(name) < 0) {
                        name = func->function_name();
                    }
                }
            }
            outputs.push_back(SelectOutput{item.expr, name});
        }
        for (auto& item : order_by) {
            if (has_aggregates) {
                if (auto col = std::dynamic_pointer_cast<sql::ColumnRefExpr>(item.expr)) {
                    for (const auto& selected : stmt.select_list) {
                        if (selected.alias.empty() || selected.alias != col->column_name()) continue;
                        std::string target = selected.alias;
                        if (plan && plan->schema() && plan->schema()->find_field_idx(target) < 0) {
                            if (auto selected_col = std::dynamic_pointer_cast<sql::ColumnRefExpr>(selected.expr)) {
                                target = selected_col->column_name();
                            } else if (auto func = std::dynamic_pointer_cast<sql::FunctionCallExpr>(selected.expr)) {
                                target = func->function_name();
                            } else {
                                item.expr = selected.expr;
                                target.clear();
                            }
                        }
                        if (!target.empty()) item.expr = std::make_shared<sql::ColumnRefExpr>(target);
                        break;
                    }
                }
            }
            auto lit = std::dynamic_pointer_cast<sql::LiteralExpr>(item.expr);
            if (!lit || lit->value().type().id != TypeId::INT64) continue;
            long long ordinal = static_cast<long long>(lit->value().as_double());
            if (ordinal < 1 || static_cast<size_t>(ordinal) > outputs.size()) {
                throw PlannerException("ORDER BY position is not in the select list");
            }
            const auto& out = outputs[static_cast<size_t>(ordinal - 1)];
            bool name_present = plan && plan->schema() && plan->schema()->find_field_idx(out.name) >= 0;
            if (name_present) {
                item.expr = std::make_shared<sql::ColumnRefExpr>(out.name);
            } else {
                item.expr = out.expr;
            }
        }
        plan = std::make_shared<LogicalSort>(plan, order_by);
    }

    if (project_after_sort) {
        std::vector<storage::Field> proj_fields;
        for (const auto& item : stmt.select_list) {
            auto star = std::dynamic_pointer_cast<sql::ColumnRefExpr>(item.expr);
            if (star && star->column_name() == "*" && item.alias.empty() && plan && plan->schema()) {
                for (const auto& field : plan->schema()->fields()) proj_fields.push_back(field);
                continue;
            }
            std::string col_name = item.alias.empty() ? item.expr->to_string() : item.alias;
            TypeId projected = TypeId::FLOAT64;
                if (expr_yields_string(item.expr, plan ? plan->schema() : nullptr)) projected = TypeId::STRING;
            if (auto lit = std::dynamic_pointer_cast<sql::LiteralExpr>(item.expr)) {
                if (lit->value().type().id == TypeId::STRING) projected = TypeId::STRING;
            }
            if (auto func = std::dynamic_pointer_cast<sql::FunctionCallExpr>(item.expr)) {
                std::string fname = func->function_name();
                for (char& c : fname) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (fname == "upper" || fname == "lower" || fname == "substr" || fname == "substring" || fname == "trim" || fname == "ltrim" || fname == "rtrim" || fname == "replace" || fname == "concat" || fname == "reverse" || fname == "right" || fname == "lpad" || fname == "rpad" || fname == "repeat" || fname == "left") projected = TypeId::STRING;
                if (fname == "nullif" && !func->arguments().empty()) {
                        auto argument = func->arguments()[0];
                        if (auto lit = std::dynamic_pointer_cast<sql::LiteralExpr>(argument)) {
                            if (lit->value().type().id == TypeId::STRING) projected = TypeId::STRING;
                        }
                        if (auto col = std::dynamic_pointer_cast<sql::ColumnRefExpr>(argument)) {
                            if (plan && plan->schema()) {
                                int idx = plan->schema()->find_field_idx(col->column_name());
                                if (idx >= 0 && plan->schema()->field(static_cast<size_t>(idx)).type.id == TypeId::STRING) {
                                    projected = TypeId::STRING;
                                }
                            }
                        }
                    }
                    if (fname == "coalesce" || fname == "ifnull") {
                        for (const auto& argument : func->arguments()) {
                            if (auto lit = std::dynamic_pointer_cast<sql::LiteralExpr>(argument)) {
                                if (lit->value().type().id == TypeId::STRING) projected = TypeId::STRING;
                            }
                            if (auto col = std::dynamic_pointer_cast<sql::ColumnRefExpr>(argument)) {
                                if (plan && plan->schema()) {
                                    int idx = plan->schema()->find_field_idx(col->column_name());
                                    if (idx >= 0 && plan->schema()->field(static_cast<size_t>(idx)).type.id == TypeId::STRING) {
                                        projected = TypeId::STRING;
                                    }
                                }
                            }
                        }
                    }
            }
            if (auto bin = std::dynamic_pointer_cast<sql::BinaryExpr>(item.expr)) {
                switch (bin->op()) {
                    case sql::BinaryOp::Equal:
                    case sql::BinaryOp::NotEqual:
                    case sql::BinaryOp::LessThan:
                    case sql::BinaryOp::LessThanOrEqual:
                    case sql::BinaryOp::GreaterThan:
                    case sql::BinaryOp::GreaterThanOrEqual:
                        projected = TypeId::BOOLEAN;
                        break;
                    default:
                        break;
                }
            }
            proj_fields.push_back(storage::Field{col_name, DataType(projected)});
        }
        plan = std::make_shared<LogicalProject>(
            plan, stmt.select_list, std::make_shared<storage::Schema>(std::move(proj_fields)));
    }


    if (has_aggregates && plan && plan->schema()) {
        std::vector<sql::SelectItem> grouped_items;
        std::vector<storage::Field> grouped_fields;
        for (const auto& item : stmt.select_list) {
            auto star = std::dynamic_pointer_cast<sql::ColumnRefExpr>(item.expr);
            if (star && star->column_name() == "*" && item.alias.empty()) {
                for (const auto& field : plan->schema()->fields()) {
                    grouped_items.push_back(sql::SelectItem{std::make_shared<sql::ColumnRefExpr>(field.name), ""});
                    grouped_fields.push_back(field);
                }
                continue;
            }
            auto rewritten = rewrite_grouped_expr(item.expr, plan->schema(), group_by);
            std::string col_name = item.alias.empty() ? item.expr->to_string() : item.alias;
            if (auto col = std::dynamic_pointer_cast<sql::ColumnRefExpr>(item.expr)) {
                if (item.alias.empty()) col_name = col->column_name();
            } else if (auto func = std::dynamic_pointer_cast<sql::FunctionCallExpr>(item.expr)) {
                if (item.alias.empty() && is_aggregate_name(func->function_name())) col_name = func->function_name();
            }
            TypeId projected = TypeId::FLOAT64;
            if (auto col = std::dynamic_pointer_cast<sql::ColumnRefExpr>(rewritten)) {
                int idx = plan->schema()->find_field_idx(col->column_name());
                if (idx >= 0) projected = plan->schema()->field(static_cast<size_t>(idx)).type.id;
            } else if (expr_yields_string(rewritten, plan->schema())) {
                projected = TypeId::STRING;
            }
            grouped_items.push_back(sql::SelectItem{rewritten, item.alias});
            grouped_fields.push_back(storage::Field{col_name, DataType(projected)});
        }
        bool same_output = grouped_items.size() == plan->schema()->num_fields();
        if (same_output) {
            for (size_t i = 0; i < grouped_items.size(); ++i) {
                auto col = std::dynamic_pointer_cast<sql::ColumnRefExpr>(grouped_items[i].expr);
                if (!col || !grouped_items[i].alias.empty() ||
                    col->column_name() != plan->schema()->field(i).name ||
                    grouped_fields[i].name != plan->schema()->field(i).name) {
                    same_output = false;
                    break;
                }
            }
        }
        if (!same_output) {
            plan = std::make_shared<LogicalProject>(
                plan, std::move(grouped_items), std::make_shared<storage::Schema>(std::move(grouped_fields)));
        }
    }

    // LIMIT
    if (stmt.limit_count >= 0 || stmt.offset_count > 0) {
        plan = std::make_shared<LogicalLimit>(plan, stmt.limit_count, stmt.offset_count);
    }

    return plan;
}

} // namespace onyx::planner
