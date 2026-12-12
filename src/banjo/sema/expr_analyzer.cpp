#include "expr_analyzer.hpp"

#include "banjo/sema/builder.hpp"
#include "banjo/sema/const_evaluator.hpp"
#include "banjo/sema/decl_body_analyzer.hpp"
#include "banjo/sema/decl_interface_analyzer.hpp"
#include "banjo/sema/expr_finalizer.hpp"
#include "banjo/sema/expr_property_analyzer.hpp"
#include "banjo/sema/generic_arg_inference.hpp"
#include "banjo/sema/meta_expr_evaluator.hpp"
#include "banjo/sema/overload_resolver.hpp"
#include "banjo/sema/resource_analyzer.hpp"
#include "banjo/sema/result_macros.hpp"
#include "banjo/sema/semantic_analyzer.hpp"
#include "banjo/sema/stmt_analyzer.hpp"
#include "banjo/sema/symbol_collector.hpp"
#include "banjo/sema/symbol_context.hpp"
#include "banjo/sir/magic_methods.hpp"
#include "banjo/sir/resource_generator.hpp"
#include "banjo/sir/sir.hpp"
#include "banjo/sir/sir_create.hpp"
#include "banjo/sir/sir_match.hpp"
#include "banjo/sir/specializer.hpp"
#include "banjo/sir/type_constraints.hpp"
#include "banjo/source/module_path.hpp"
#include "banjo/utils/macros.hpp"
#include "banjo/utils/utils.hpp"

#include <optional>
#include <string_view>
#include <variant>
#include <vector>

namespace banjo::sema {

static const std::initializer_list<sir::BinaryOp> NUMERIC_OPS{
    sir::BinaryOp::ADD,
    sir::BinaryOp::SUB,
    sir::BinaryOp::MUL,
    sir::BinaryOp::DIV,
    sir::BinaryOp::EQ,
    sir::BinaryOp::NE,
    sir::BinaryOp::GT,
    sir::BinaryOp::LT,
    sir::BinaryOp::GE,
    sir::BinaryOp::LE,
};

static const std::initializer_list<sir::BinaryOp> INTEGER_OPS{
    sir::BinaryOp::MOD,
    sir::BinaryOp::BIT_AND,
    sir::BinaryOp::BIT_OR,
    sir::BinaryOp::BIT_XOR,
    sir::BinaryOp::SHL,
    sir::BinaryOp::SHR,
};

static const std::initializer_list<sir::BinaryOp> LOGICAL_OPS{
    sir::BinaryOp::AND,
    sir::BinaryOp::OR,
};

ExprAnalyzer::ExprAnalyzer(SemanticAnalyzer &analyzer, unsigned flags /* = 0x00000000 */)
  : analyzer{analyzer},
    flags{flags} {}

Result ExprAnalyzer::analyze_value(sir::Expr &expr) {
    Result result = Result::SUCCESS;

    RESULT_MERGE(result, analyze_value_uncoerced(expr));
    RESULT_MERGE(result, ExprFinalizer{analyzer}.finalize(expr));

    return result;
}

Result ExprAnalyzer::analyze_value(sir::Expr &expr, sir::Expr expected_type) {
    Result result = Result::SUCCESS;

    RESULT_MERGE(result, analyze_value_uncoerced(expr));
    RESULT_MERGE(result, ExprFinalizer{analyzer}.finalize_by_coercion(expr, expected_type));

    return result;
}

Result ExprAnalyzer::analyze_value_uncoerced(sir::Expr &expr) {
    RESULT_PROPAGATE(analyze_uncoerced(expr));

    sir::ExprCategory category = expr.get_category();

    if (category != sir::ExprCategory::VALUE && category != sir::ExprCategory::VALUE_OR_TYPE) {
        analyzer.report_generator.report_err_expr_category(expr, sir::ExprCategory::VALUE);
        return Result::ERROR;
    }

    return Result::SUCCESS;
}

Result ExprAnalyzer::analyze_type(sir::Expr &expr) {
    RESULT_PROPAGATE(analyze_uncoerced(expr));

    sir::ExprCategory category = expr.get_category();

    if (category != sir::ExprCategory::TYPE && category != sir::ExprCategory::VALUE_OR_TYPE) {
        analyzer.report_generator.report_err_expr_category(expr, sir::ExprCategory::TYPE);
        return Result::ERROR;
    }

    if (auto symbol_expr = expr.match<sir::SymbolExpr>()) {
        if (!symbol_expr->symbol.get_generic_params().empty()) {
            analyzer.report_generator.report_err_missing_generic_args(expr, symbol_expr->symbol);
            return Result::ERROR;
        }
    }

    return Result::SUCCESS;
}

Result ExprAnalyzer::analyze(sir::Expr &expr, sir::ExprCategory expected_category) {
    RESULT_PROPAGATE(analyze(expr));

    sir::ExprCategory category = expr.get_category();

    if (category != expected_category) {
        analyzer.report_generator.report_err_expr_category(expr, expected_category);
        return Result::ERROR;
    }

    if (auto symbol_expr = expr.match<sir::SymbolExpr>()) {
        if (!symbol_expr->symbol.get_generic_params().empty()) {
            analyzer.report_generator.report_err_missing_generic_args(expr, symbol_expr->symbol);
            return Result::ERROR;
        }
    }

    return Result::SUCCESS;
}

Result ExprAnalyzer::analyze(sir::Expr &expr) {
    Result result = Result::SUCCESS;

    RESULT_MERGE(result, analyze_uncoerced(expr));
    RESULT_MERGE(result, ExprFinalizer{analyzer}.finalize(expr));

    return result;
}

Result ExprAnalyzer::analyze(sir::Expr &expr, sir::Expr expected_type) {
    Result result = Result::SUCCESS;

    RESULT_MERGE(result, analyze_uncoerced(expr));
    RESULT_MERGE(result, ExprFinalizer{analyzer}.finalize_by_coercion(expr, expected_type));

    return result;
}

Result ExprAnalyzer::analyze_uncoerced(sir::Expr &expr) {
    Result result = Result::SUCCESS;

    // FIXME: Hack because range expressions get analyzed twice.
    if (analyzer.get_resolved_type(expr).is<sir::ReferenceType>()) {
        return Result::SUCCESS;
    }

    bool is_ref = false;

    if (auto unary_expr = expr.match<sir::UnaryExpr>()) {
        is_ref = unary_expr->op == sir::UnaryOp::REF || unary_expr->op == sir::UnaryOp::REF_MUT;
    }

    SIR_MATCH_EXPR(
        expr,
        SIR_MATCH_IMPOSSIBLE,                           // empty
        result = analyze_int_literal(*inner),           // int_literal
        result = analyze_fp_literal(*inner),            // fp_literal
        result = analyze_bool_literal(*inner),          // bool_literal
        result = analyze_char_literal(*inner),          // char_literal
        result = analyze_null_literal(*inner),          // null_literal
        result = analyze_none_literal(*inner),          // none_literal
        result = analyze_undefined_literal(*inner),     // undefined_literal
        result = analyze_array_literal(*inner, expr),   // array_literal
        result = analyze_string_literal(*inner),        // string_literal
        result = analyze_struct_literal(*inner),        // struct_literal
        SIR_MATCH_IGNORE,                               // union_case_literal
        result = analyze_map_literal(*inner, expr),     // map_literal
        result = analyze_closure_literal(*inner, expr), // closure_literal
        SIR_MATCH_IGNORE,                               // symbol_expr
        result = analyze_binary_expr(*inner, expr),     // binary_expr
        result = analyze_unary_expr(*inner, expr),      // unary_expr
        result = analyze_cast_expr(*inner),             // cast_expr
        SIR_MATCH_IGNORE,                               // index_expr
        result = analyze_call_expr(*inner, expr),       // call_expr
        SIR_MATCH_IGNORE,                               // field_expr
        analyze_range_expr(*inner),                     // range_expr
        result = analyze_if_expr(*inner),               // if_expr
        result = analyze_return_expr(*inner),           // return_expr
        result = analyze_try_expr(*inner),              // try_expr
        analyze_tuple_expr(*inner),                     // tuple_expr
        SIR_MATCH_IGNORE,                               // coercion_expr
        SIR_MATCH_IGNORE,                               // specialize_expr
        SIR_MATCH_IGNORE,                               // primitive_type
        SIR_MATCH_IGNORE,                               // pointer_type
        result = analyze_static_array_type(*inner),     // static_array_type
        analyze_func_type(*inner),                      // func_type
        result = analyze_optional_type(*inner, expr),   // optional_type
        result = analyze_result_type(*inner, expr),     // result_type
        result = analyze_array_type(*inner, expr),      // array_type
        result = analyze_map_type(*inner, expr),        // map_type
        result = analyze_closure_type(*inner),          // closure_type
        result = analyze_reference_type(*inner),        // reference_type
        SIR_MATCH_IGNORE,                               // never_type
        result = analyze_ident_expr(*inner, expr),      // ident_expr
        result = analyze_star_expr(*inner, expr),       // star_expr
        result = analyze_bracket_expr(*inner, expr),    // bracket_expr
        result = analyze_dot_expr(*inner, expr),        // dot_expr
        SIR_MATCH_IGNORE,                               // pseudo_type
        result = analyze_meta_access(*inner),           // meta_access
        result = analyze_meta_field_expr(*inner),       // meta_field_expr
        result = analyze_meta_call_expr(*inner, expr),  // meta_call_expr
        SIR_MATCH_IMPOSSIBLE,                           // init_expr
        SIR_MATCH_IMPOSSIBLE,                           // move_expr
        SIR_MATCH_IMPOSSIBLE,                           // deinit_expr
        result = analyze_type_check_expr(*inner),       // type_check_expr
        SIR_MATCH_IMPOSSIBLE,                           // builtin_expr
        SIR_MATCH_IMPOSSIBLE,                           // placeholder_expr
        result = Result::ERROR                          // error
    );

    if (result != Result::SUCCESS) {
        return result;
    }

    if (!(flags & DONT_RESOLVE_TYPE_ALIASES)) {
        resolve_type_aliases(expr);
    }

    if (!is_ref) {
        if (auto reference_type = analyzer.get_resolved_type(expr).match<sir::ReferenceType>()) {
            expr = analyzer.create<sir::UnaryExpr>({
                .ast_node = expr.get_ast_node(),
                .type = reference_type->base_type,
                .op = sir::UnaryOp::DEREF,
                .value = expr,
            });
        }
    }

    return Result::SUCCESS;
}

Result ExprAnalyzer::analyze_int_literal(sir::IntLiteral &int_literal) {
    int_literal.type = analyzer.builder.create_pseudo_type(sir::PseudoTypeKind::INT_LITERAL);
    return Result::SUCCESS;
}

Result ExprAnalyzer::analyze_fp_literal(sir::FPLiteral &fp_literal) {
    fp_literal.type = analyzer.builder.create_pseudo_type(sir::PseudoTypeKind::FP_LITERAL);
    return Result::SUCCESS;
}

Result ExprAnalyzer::analyze_bool_literal(sir::BoolLiteral &bool_literal) {
    bool_literal.type = analyzer.builder.create_primitive_type(sir::Primitive::BOOL);
    return Result::SUCCESS;
}

Result ExprAnalyzer::analyze_char_literal(sir::CharLiteral &char_literal) {
    char_literal.type = analyzer.builder.create_pseudo_type(sir::PseudoTypeKind::CHAR_LITERAL);
    return Result::SUCCESS;
}

Result ExprAnalyzer::analyze_null_literal(sir::NullLiteral &null_literal) {
    null_literal.type = analyzer.builder.create_pseudo_type(sir::PseudoTypeKind::NULL_LITERAL);
    return Result::SUCCESS;
}

Result ExprAnalyzer::analyze_none_literal(sir::NoneLiteral &none_literal) {
    none_literal.type = analyzer.builder.create_pseudo_type(sir::PseudoTypeKind::NONE_LITERAL);
    return Result::SUCCESS;
}

Result ExprAnalyzer::analyze_undefined_literal(sir::UndefinedLiteral &undefined_literal) {
    undefined_literal.type = analyzer.builder.create_pseudo_type(sir::PseudoTypeKind::UNDEFINED_LITERAL);
    return Result::SUCCESS;
}

Result ExprAnalyzer::analyze_array_literal(sir::ArrayLiteral &array_literal, sir::Expr &out_expr) {
    // FIXME: Error handling for mixing values and types

    Result result = Result::SUCCESS;

    for (sir::Expr &value : array_literal.values) {
        RESULT_MERGE(result, analyze_uncoerced(value));
    }

    RESULT_PROPAGATE(result);

    if (array_literal.values.size() == 1 && array_literal.values[0].is_type()) {
        out_expr = analyzer.create<sir::ArrayType>({
            .ast_node = array_literal.ast_node,
            .base_type = array_literal.values[0],
        });

        return analyze_array_type(out_expr.as<sir::ArrayType>(), out_expr);
    } else {
        array_literal.type = analyzer.builder.create_pseudo_type(sir::PseudoTypeKind::ARRAY_LITERAL);
    }

    return Result::SUCCESS;
}

Result ExprAnalyzer::analyze_string_literal(sir::StringLiteral &string_literal) {
    string_literal.type = analyzer.builder.create_pseudo_type(sir::PseudoTypeKind::STRING_LITERAL);
    return Result::SUCCESS;
}

Result ExprAnalyzer::analyze_struct_literal(sir::StructLiteral &struct_literal) {
    Result result = Result::SUCCESS;

    if (struct_literal.type) {
        RESULT_PROPAGATE(analyze_type(struct_literal.type));

        if (!struct_literal.type.match_concrete<sir::StructDef>()) {
            analyzer.report_generator.report_err_expected_struct(struct_literal.type);
        }
    }

    for (sir::StructLiteralEntry &entry : struct_literal.entries) {
        if (entry.ident.is_completion_token()) {
            analyzer.completion_context = CompleteInStructLiteral{.struct_literal = &struct_literal};
            continue;
        }

        RESULT_MERGE(result, analyze_value_uncoerced(entry.value));
    }

    return result;
}

Result ExprAnalyzer::analyze_map_literal(sir::MapLiteral &map_literal, sir::Expr &out_expr) {
    // FIXME: Error handling for fixing values and types

    Result result = Result::SUCCESS;

    for (sir::MapLiteralEntry &entry : map_literal.entries) {
        RESULT_MERGE(result, analyze_uncoerced(entry.key));
        RESULT_MERGE(result, analyze_uncoerced(entry.value));
    }

    RESULT_PROPAGATE(result);

    sir::ExprCategory first_key_category = map_literal.entries[0].key.get_category();
    sir::ExprCategory first_value_category = map_literal.entries[0].value.get_category();

    if (first_key_category == sir::ExprCategory::VALUE && first_value_category == sir::ExprCategory::VALUE) {
        map_literal.type = analyzer.builder.create_pseudo_type(sir::PseudoTypeKind::MAP_LITERAL);
        return Result::SUCCESS;
    } else if (first_key_category == sir::ExprCategory::TYPE && first_value_category == sir::ExprCategory::TYPE) {
        out_expr = analyzer.create(
            sir::MapType{
                .ast_node = map_literal.ast_node,
                .key_type = map_literal.entries[0].key,
                .value_type = map_literal.entries[0].value,
            }
        );

        return analyze_map_type(out_expr.as<sir::MapType>(), out_expr);
    } else {
        // TODO: Report error
        return Result::ERROR;
    }
}

Result ExprAnalyzer::analyze_closure_literal(sir::ClosureLiteral &closure_literal, sir::Expr &out_expr) {
    sir::Expr addr_type = analyzer.builder.create_primitive_type(sir::Primitive::ADDR);

    sir::TupleExpr *data_type = analyzer.create<sir::TupleExpr>({
        .ast_node = nullptr,
        .type = nullptr,
        .exprs = {},
    });

    unsigned num_args = closure_literal.func_type.params.size() + 1;
    std::span<sir::Param> generated_params = analyzer.allocate_array<sir::Param>(num_args);

    generated_params[0] = sir::Param{
        .ast_node = nullptr,
        .name = {},
        .type = addr_type,
    };

    for (unsigned i = 0; i < closure_literal.func_type.params.size(); i++) {
        generated_params[i + 1] = closure_literal.func_type.params[i];
    }

    sir::FuncType generated_func_type{
        .ast_node = closure_literal.func_type.ast_node,
        .params = generated_params,
        .return_type = closure_literal.func_type.return_type,
    };

    sir::FuncDef *generated_func = analyzer.create<sir::FuncDef>({
        .ast_node = closure_literal.ast_node,
        .ident{.ast_node = nullptr, .value{}},
        .parent = nullptr,
        .type = generated_func_type,
        .block = *closure_literal.block,
        .attrs = nullptr,
        .generic_params = analyzer.get_decl().get_generic_params(),
    });

    ClosureContext closure_ctx{
        .captured_vars{},
        .data_type = data_type,
        .parent_symbol_table = &analyzer.get_symbol_table(),
    };

    SymbolCollector(analyzer).collect_closure_def(*generated_func);
    DeclInterfaceAnalyzer(analyzer).visit_func_def(*generated_func);
    DeclBodyAnalyzer(analyzer).visit_closure_def(*generated_func, closure_ctx);
    ResourceAnalyzer(analyzer).visit_func_def(*generated_func);

    data_type->exprs = analyzer.allocate_array<sir::Expr>(closure_ctx.captured_vars.size());
    std::span<sir::Expr> capture_values = analyzer.allocate_array<sir::Expr>(closure_ctx.captured_vars.size());

    for (unsigned i = 0; i < closure_ctx.captured_vars.size(); i++) {
        sir::Symbol captured_var = closure_ctx.captured_vars[i];
        sir::Expr type = captured_var.get_type();

        sir::Expr value = analyzer.create<sir::SymbolExpr>({
            .ast_node = nullptr,
            .type = type,
            .symbol = captured_var,
        });

        data_type->exprs[i] = type;
        capture_values[i] = value;
    }

    std::optional<sir::Resource> deinit_resource =
        sir::ResourceGenerator{analyzer.mod->trivial_arena}.create_resource(data_type);

    std::span<sir::Param> deinit_params = analyzer.create_array<sir::Param>({
        sir::Param{
            .ast_node = nullptr,
            .name{.ast_node = nullptr, .value = "data"},
            .type = sir::create_primitive_type(*analyzer.mod, sir::Primitive::ADDR),
            .attrs = nullptr,
        },
    });

    sir::Param *deinit_param = &deinit_params[0];

    sir::FuncDef *deinit_func = analyzer.create<sir::FuncDef>({
        .ast_node = nullptr,
        .ident{.ast_node = nullptr, .value{}},
        .parent = nullptr,
        .type{
            .ast_node = nullptr,
            .params = deinit_params,
            .return_type = analyzer.builder.create_primitive_type(sir::Primitive::VOID),
        },
        .block{
            .ast_node = nullptr,
            .stmts{},
            .symbol_table = analyzer.create<sir::SymbolTable>({}),
            .resources{},
        },
        .attrs = nullptr,
        .generic_params = analyzer.get_decl().get_generic_params(),
    });

    if (deinit_resource) {
        sir::DeinitExpr *deinit_expr = analyzer.create<sir::DeinitExpr>({
            .ast_node = nullptr,
            .type = data_type,
            .value = analyzer.create<sir::UnaryExpr>({
                .ast_node = nullptr,
                .type = data_type,
                .op = sir::UnaryOp::DEREF,
                .value = analyzer.create<sir::CastExpr>({
                    .ast_node = nullptr,
                    .type = analyzer.builder.create_pointer_type(data_type),
                    .value = analyzer.create<sir::SymbolExpr>({
                        .ast_node = nullptr,
                        .type = deinit_param->type,
                        .symbol = deinit_param,
                    }),
                }),
            }),
            .resource = analyzer.create(*deinit_resource),
        });

        deinit_func->block.stmts.push_back(analyzer.create<sir::Expr>(deinit_expr));
    }

    generated_func->block.symbol_table->parent = analyzer.get_block().symbol_table;
    deinit_func->block.symbol_table->parent = analyzer.get_block().symbol_table;
    deinit_func->block.symbol_table->insert_local(deinit_param->name.value, deinit_param);

    sir::DeclBlock &decl_block = analyzer.get_mod().block;
    decl_block.shadow_funcs.push_back(generated_func);
    decl_block.shadow_funcs.push_back(deinit_func);

    sir::StructDef &std_closure_def = *analyzer.std_closure_def;
    sir::FuncDef &new_def_generic = std_closure_def.block.symbol_table->look_up_local("new").as<sir::FuncDef>();
    std::span<sir::Expr> generic_args = analyzer.create_array<sir::Expr>({data_type});

    sir::Expr callee = analyzer.create<sir::SpecializeExpr>({
        .ast_node = nullptr,
        .type = sir::Specializer{analyzer.mod->trivial_arena, new_def_generic.generic_params, generic_args}
                    .specialize_func_type(new_def_generic.type),
        .symbol = &new_def_generic,
        .args = generic_args,
    });

    sir::Expr func_reference;
    sir::Expr deinit_reference;

    if (generated_func->generic_params.empty()) {
        func_reference = analyzer.create<sir::SymbolExpr>({
            .ast_node = nullptr,
            .type = &generated_func->type,
            .symbol = generated_func,
        });

        deinit_reference = analyzer.create<sir::SymbolExpr>({
            .ast_node = nullptr,
            .type = &deinit_func->type,
            .symbol = deinit_func,
        });
    } else {
        unsigned num_generic_args = generated_func->generic_params.size();
        std::span<sir::Expr> generic_args = analyzer.allocate_array<sir::Expr>(num_generic_args);

        for (unsigned i = 0; i < num_generic_args; i++) {
            generic_args[i] = analyzer.create<sir::SymbolExpr>({
                .ast_node = nullptr,
                .type = nullptr,
                .symbol = generated_func->generic_params[i],
            });
        }

        func_reference = specialize(generated_func, generic_args, nullptr);
        deinit_reference = specialize(deinit_func, generic_args, nullptr);
    }

    analyze_func_type(closure_literal.func_type);

    out_expr = analyzer.create<sir::CallExpr>({
        .ast_node = nullptr,
        .type = analyzer.create<sir::ClosureType>({
            .ast_node = nullptr,
            .func_type = closure_literal.func_type,
            .underlying_struct = &std_closure_def,
        }),
        .callee = callee,
        .args = analyzer.create_array<sir::Expr>({
            analyzer.create<sir::CastExpr>({
                .ast_node = nullptr,
                .type = addr_type,
                .value = func_reference,
            }),
            analyzer.create<sir::CastExpr>({
                .ast_node = nullptr,
                .type = addr_type,
                .value = deinit_reference,
            }),
            analyzer.create<sir::TupleExpr>({
                .ast_node = nullptr,
                .type = data_type,
                .exprs = capture_values,
            }),
        }),
    });

    return Result::SUCCESS;
}

Result ExprAnalyzer::analyze_binary_expr(sir::BinaryExpr &binary_expr, sir::Expr &out_expr) {
    Result result = Result::SUCCESS;
    RESULT_MERGE(result, analyze_uncoerced(binary_expr.lhs));
    RESULT_MERGE(result, analyze_uncoerced(binary_expr.rhs));
    RESULT_PROPAGATE(result);

    if (binary_expr.lhs.is_symbol<sir::GenericParam>() && binary_expr.rhs.is_type()) {
        return analyze_binary_expr_type_check(binary_expr, out_expr);
    }

    sir::ExprCategory lhs_category = binary_expr.lhs.get_category();
    sir::ExprCategory rhs_category = binary_expr.rhs.get_category();

    if (lhs_category != sir::ExprCategory::VALUE && lhs_category != sir::ExprCategory::VALUE_OR_TYPE) {
        analyzer.report_generator.report_err_expr_category(binary_expr.lhs, sir::ExprCategory::VALUE);
        RESULT_MERGE(result, Result::ERROR);
    }

    if (rhs_category != sir::ExprCategory::VALUE && rhs_category != sir::ExprCategory::VALUE_OR_TYPE) {
        analyzer.report_generator.report_err_expr_category(binary_expr.rhs, sir::ExprCategory::VALUE);
        RESULT_MERGE(result, Result::ERROR);
    }

    RESULT_PROPAGATE(result);

    sir::Expr lhs_type = analyzer.get_resolved_type(binary_expr.lhs);

    if (auto generic_param = lhs_type.match_symbol<sir::GenericParam>()) {
        return analyze_binary_expr_generic(binary_expr, *generic_param, out_expr);
    }

    switch (binary_op_impl(binary_expr.op, lhs_type)) {
        case OperatorImpl::BUILTIN: return analyze_binary_expr_builtin(binary_expr);
        case OperatorImpl::OVERLOAD: return analyze_binary_expr_overload(binary_expr, out_expr);
        case OperatorImpl::NONE: break;
    }

    if (utils::is_one_of(binary_expr.op, LOGICAL_OPS)) {
        // TODO: Check right-hand side
        analyzer.report_generator.report_err_expected_bool(binary_expr.lhs);
    } else {
        analyzer.report_generator.report_err_cannot_apply_operator(binary_expr);
    }

    return Result::ERROR;
}

Result ExprAnalyzer::analyze_binary_expr_builtin(sir::BinaryExpr &binary_expr) {
    Result result = Result::SUCCESS;

    sir::Expr lhs_type = analyzer.get_resolved_type(binary_expr.lhs);
    sir::Expr rhs_type = analyzer.get_resolved_type(binary_expr.rhs);

    bool can_lhs_be_coerced = can_be_coerced(binary_expr.lhs);
    bool can_rhs_be_coerced = can_be_coerced(binary_expr.rhs);

    if (!can_lhs_be_coerced && !can_rhs_be_coerced) {
        RESULT_MERGE(result, ExprFinalizer{analyzer}.finalize(binary_expr.lhs));
        RESULT_MERGE(result, ExprFinalizer{analyzer}.finalize(binary_expr.rhs));
        RESULT_PROPAGATE(result);
    } else if (can_lhs_be_coerced && !can_rhs_be_coerced) {
        RESULT_PROPAGATE(ExprFinalizer{analyzer}.finalize(binary_expr.rhs));
        RESULT_PROPAGATE(ExprFinalizer{analyzer}.finalize_by_coercion(binary_expr.lhs, rhs_type));
    } else if (can_rhs_be_coerced && !can_lhs_be_coerced) {
        RESULT_PROPAGATE(ExprFinalizer{analyzer}.finalize(binary_expr.lhs));
        RESULT_PROPAGATE(ExprFinalizer(analyzer).finalize_by_coercion(binary_expr.rhs, lhs_type));
    } else {
        if (binary_expr.is_numeric_op()) {
            binary_expr.type = analyzer.get_resolved_type(binary_expr.lhs);
            return Result::SUCCESS;
        } else {
            RESULT_MERGE(result, ExprFinalizer{analyzer}.finalize(binary_expr.lhs));
            RESULT_MERGE(result, ExprFinalizer{analyzer}.finalize(binary_expr.rhs));
            RESULT_PROPAGATE(result);
        }
    }

    lhs_type = analyzer.get_resolved_type(binary_expr.lhs);
    rhs_type = analyzer.get_resolved_type(binary_expr.rhs);
    bool types_equal = lhs_type == rhs_type;

    if (lhs_type != rhs_type) {
        if (lhs_type.is_addr_like_type()) {
            binary_expr.rhs = create_isize_cast(binary_expr.rhs);
            types_equal = true;
        } else if (rhs_type.is_addr_like_type()) {
            binary_expr.lhs = create_isize_cast(binary_expr.lhs);
            types_equal = true;
        }
    }

    if (binary_expr.is_numeric_op()) {
        if (!types_equal) {
            analyzer.report_generator.report_err_type_mismatch(binary_expr.rhs, lhs_type, rhs_type);
            return Result::ERROR;
        }

        binary_expr.type = lhs_type;
    } else if (binary_expr.is_comparison_op()) {
        binary_expr.type = sir::create_primitive_type(analyzer.get_mod(), sir::Primitive::BOOL);

        if (!types_equal) {
            analyzer.report_generator.report_err_type_mismatch(binary_expr.rhs, lhs_type, rhs_type);
            return Result::ERROR;
        }
    } else if (binary_expr.is_logical_op()) {
        if (!rhs_type.is_primitive_type(sir::Primitive::BOOL)) {
            analyzer.report_generator.report_err_expected_bool(binary_expr.rhs);
            RESULT_MERGE(result, Result::ERROR);
        }

        binary_expr.type = sir::create_primitive_type(analyzer.get_mod(), sir::Primitive::BOOL);
    } else {
        ASSERT_UNREACHABLE;
    }

    return result;
}

Result ExprAnalyzer::analyze_binary_expr_overload(sir::BinaryExpr &binary_expr, sir::Expr &out_expr) {
    RESULT_PROPAGATE(ExprFinalizer{analyzer}.finalize(binary_expr.lhs));

    auto concrete_struct = analyzer.get_resolved_type(binary_expr.lhs).match_concrete<sir::StructDef>();
    std::string_view impl_name = sir::MagicMethods::look_up(binary_expr.op);
    sir::Symbol symbol = concrete_struct->def->block.symbol_table->look_up_local(impl_name);

    if (!symbol) {
        analyzer.report_generator.report_err_operator_overload_not_found(binary_expr);
        return Result::ERROR;
    }

    std::span<sir::Expr> call_args = analyzer.create_array<sir::Expr>({binary_expr.lhs, binary_expr.rhs});
    return analyze_operator_overload_call(symbol, call_args, out_expr, concrete_struct->generic_args);
}

Result ExprAnalyzer::analyze_binary_expr_generic(
    sir::BinaryExpr &binary_expr,
    sir::GenericParam &generic_param,
    sir::Expr &out_expr
) {
    Result result = Result::SUCCESS;

    sir::ProtoDef *proto_def = proto_of(binary_expr.op);
    sir::TypeConstraint constraint = generic_param.constraint;

    // TODO: Don't just override the constraint.
    if (sir::TypeNarrowing *narrowing = analyzer.find_type_narrowing(generic_param)) {
        if (narrowing->constraint.match_concrete<sir::ProtoDef>()) {
            constraint = sir::TypeConstraint{
                .kind = sir::TypeConstraint::Kind::INTERSECTION,
                .components{&narrowing->constraint, 1},
            };
        }
    }

    sir::Expr rhs_type = analyzer.get_resolved_type(binary_expr.rhs);
    sir::Concrete<sir::ProtoDef> concrete_proto{proto_def, std::span{&rhs_type, 1}};

    if (!proto_def || !sir::implements(constraint, concrete_proto)) {
        analyzer.report_generator.report_err_cannot_apply_operator(binary_expr);
        return Result::ERROR;
    }

    RESULT_MERGE(result, ExprFinalizer{analyzer}.finalize(binary_expr.lhs));
    RESULT_MERGE(result, ExprFinalizer{analyzer}.finalize(binary_expr.rhs));
    RESULT_PROPAGATE(result);

    sir::Expr return_type = concrete_proto.def->func_decls[0].get_type().return_type;
    sir::Specializer specializer{analyzer.mod->trivial_arena, concrete_proto};
    return_type = specializer.specialize_expr(return_type);

    out_expr = analyzer.create<sir::PlaceholderExpr>({
        .ast_node = nullptr,
        .type = return_type,
        .kind = sir::PlaceholderExpr::BinaryExpr{
            .op = binary_expr.op,
            .lhs = binary_expr.lhs,
            .rhs = binary_expr.rhs,
        },
    });

    return Result::SUCCESS;
}

Result ExprAnalyzer::analyze_binary_expr_type_check(sir::BinaryExpr &binary_expr, sir::Expr &out_expr) {
    out_expr = analyzer.create(
        sir::TypeCheckExpr{
            .ast_node = binary_expr.ast_node,
            .type = sir::create_primitive_type(*analyzer.mod, sir::Primitive::BOOL),
            .type_to_check = binary_expr.lhs,
            .constraint = binary_expr.rhs,
        }
    );

    if (auto generic_param = binary_expr.lhs.match_symbol<sir::GenericParam>()) {
        type_narrowing = sir::TypeNarrowing{
            .generic_param = generic_param,
            .constraint = binary_expr.rhs,
        };
    }

    return Result::SUCCESS;
}

Result ExprAnalyzer::analyze_unary_expr(sir::UnaryExpr &unary_expr, sir::Expr &out_expr) {
    if (unary_expr.op == sir::UnaryOp::DEREF) {
        return Result::SUCCESS;
    }

    // Deref unary operations are handled by `analyze_star_expr`.
    // FIXME: This assumption can currently fail due to the meta expression evaulator analyzing
    // expressions twice.
    ASSUME(unary_expr.op != sir::UnaryOp::DEREF);

    RESULT_PROPAGATE(analyze_uncoerced(unary_expr.value));

    switch (unary_expr.op) {
        case sir::UnaryOp::ADDR: return analyze_addr_expr(unary_expr);
        case sir::UnaryOp::REF:
        case sir::UnaryOp::REF_MUT: return analyze_ref_expr(unary_expr, out_expr);
        case sir::UnaryOp::SHARE: return analyze_share_expr(unary_expr, out_expr);
        default: break;
    }

    sir::Expr value_type = analyzer.get_resolved_type(unary_expr.value);

    if (auto generic_param = value_type.match_symbol<sir::GenericParam>()) {
        return analyze_unary_expr_generic(unary_expr, *generic_param, out_expr);
    }

    if (unary_expr.op == sir::UnaryOp::NOT && !value_type.is_primitive_type(sir::Primitive::BOOL)) {
        analyzer.report_generator.report_err_expected_bool(unary_expr.value);
        return Result::ERROR;
    }

    switch (unary_op_impl(unary_expr.op, value_type)) {
        case OperatorImpl::BUILTIN: return analyze_unary_expr_builtin(unary_expr);
        case OperatorImpl::OVERLOAD: return analyze_unary_expr_overload(unary_expr, out_expr);
        case OperatorImpl::NONE: break;
    }

    analyzer.report_generator.report_err_cannot_apply_operator(unary_expr);
    return Result::ERROR;
}

Result ExprAnalyzer::analyze_addr_expr(sir::UnaryExpr &unary_expr) {
    RESULT_PROPAGATE(ExprFinalizer{analyzer}.finalize(unary_expr.value));
    unary_expr.type = analyzer.builder.create_pointer_type(unary_expr.value.get_type());

    ExprProperties props = ExprPropertyAnalyzer{}.analyze(unary_expr.value);

    if (props.mutability == Mutability::IMMUTABLE_REF) {
        analyzer.report_generator.report_err_cannot_create_pointer_to_immut(&unary_expr, props.base_value);
        return Result::ERROR;
    }

    return Result::SUCCESS;
}

Result ExprAnalyzer::analyze_ref_expr(sir::UnaryExpr &unary_expr, sir::Expr &out_expr) {
    RESULT_PROPAGATE(ExprFinalizer{analyzer}.finalize(unary_expr.value));

    bool mut = unary_expr.op == sir::UnaryOp::REF_MUT;

    if (unary_expr.value.is_type()) {
        out_expr = analyzer.builder.create_reference_type(unary_expr.value, mut);
    } else {
        unary_expr.op = sir::UnaryOp::ADDR;
        unary_expr.type = analyzer.builder.create_reference_type(unary_expr.value.get_type(), mut);
    }

    return Result::SUCCESS;
}

Result ExprAnalyzer::analyze_share_expr(sir::UnaryExpr &unary_expr, sir::Expr &out_expr) {
    RESULT_PROPAGATE(ExprFinalizer{analyzer}.finalize(unary_expr.value));

    sir::StructDef &struct_def = *analyzer.std_shared_def;

    if (unary_expr.value.is_type()) {
        std::span<sir::Expr> generic_args = analyzer.create_array({unary_expr.value});
        out_expr = specialize(&struct_def, generic_args, unary_expr.ast_node);
    } else {
        sir::Concrete<sir::FuncDef> concrete_func{
            .def = &struct_def.block.symbol_table->look_up_local("new").as<sir::FuncDef>(),
            .generic_args = analyzer.create_array({analyzer.get_resolved_type(unary_expr.value)}),
        };

        out_expr = sir::create_call(analyzer.get_mod(), concrete_func, analyzer.create_array({unary_expr.value}));
    }

    return Result::SUCCESS;
}

Result ExprAnalyzer::analyze_unary_expr_builtin(sir::UnaryExpr &unary_expr) {
    sir::Expr value_type = analyzer.get_resolved_type(unary_expr.value);

    switch (unary_expr.op) {
        case sir::UnaryOp::NEG:
        case sir::UnaryOp::BIT_NOT:
        case sir::UnaryOp::NOT: unary_expr.type = value_type; break;
        default: ASSERT_UNREACHABLE;
    }

    return Result::SUCCESS;
}

Result ExprAnalyzer::analyze_unary_expr_overload(sir::UnaryExpr &unary_expr, sir::Expr &out_expr) {
    RESULT_PROPAGATE(ExprFinalizer{analyzer}.finalize(unary_expr.value));

    auto concrete_struct = analyzer.get_resolved_type(unary_expr.value).match_concrete<sir::StructDef>();
    std::string_view impl_name = sir::MagicMethods::look_up(unary_expr.op);
    sir::Symbol symbol = concrete_struct->def->block.symbol_table->look_up_local(impl_name);

    if (!symbol) {
        analyzer.report_generator.report_err_operator_overload_not_found(unary_expr);
        return Result::ERROR;
    }

    std::span<sir::Expr> call_args = analyzer.create_array<sir::Expr>({unary_expr.value});
    return analyze_operator_overload_call(symbol, call_args, out_expr, concrete_struct->generic_args);
}

Result ExprAnalyzer::analyze_unary_expr_generic(
    sir::UnaryExpr &unary_expr,
    sir::GenericParam &generic_param,
    sir::Expr &out_expr
) {
    sir::ProtoDef *proto_def = proto_of(unary_expr.op);
    sir::TypeConstraint constraint = generic_param.constraint;

    // TODO: Don't just override the constraint.
    if (sir::TypeNarrowing *narrowing = analyzer.find_type_narrowing(generic_param)) {
        if (narrowing->constraint.match_concrete<sir::ProtoDef>()) {
            constraint = sir::TypeConstraint{
                .kind = sir::TypeConstraint::Kind::INTERSECTION,
                .components{&narrowing->constraint, 1},
            };
        }
    }

    if (!proto_def || !sir::implements(constraint, {proto_def})) {
        analyzer.report_generator.report_err_cannot_apply_operator(unary_expr);
        return Result::ERROR;
    }

    RESULT_PROPAGATE(ExprFinalizer{analyzer}.finalize(unary_expr.value));
    // sir::Expr return_type = proto_def->func_decls[0].get_type().return_type;

    // HACK: Currently, all unary protos return `self.type`.
    sir::Expr return_type = analyzer.get_resolved_type(unary_expr.value);

    out_expr = analyzer.create<sir::PlaceholderExpr>({
        .ast_node = nullptr,
        .type = return_type,
        .kind = sir::PlaceholderExpr::UnaryExpr{
            .op = unary_expr.op,
            .value = unary_expr.value,
        },
    });

    return Result::SUCCESS;
}

Result ExprAnalyzer::analyze_cast_expr(sir::CastExpr &cast_expr) {
    Result result = Result::SUCCESS;

    RESULT_MERGE(result, analyze_value(cast_expr.value));
    RESULT_MERGE(result, analyze_type(cast_expr.type));
    RESULT_PROPAGATE(result);

    sir::Expr from = analyzer.get_resolved_type(cast_expr.value);
    sir::Expr to = cast_expr.type;
    bool is_cast_possible;

    if (from.is_int_type()) {
        is_cast_possible = to.is_int_type() || to.is_fp_type() || to.is_primitive_type(sir::Primitive::CHAR) ||
                           to.is_addr_like_type() || to.is_symbol<sir::EnumDef>();
    } else if (from.is_fp_type()) {
        is_cast_possible = to.is_int_type() || to.is_fp_type();
    } else if (from.is_primitive_type(sir::Primitive::CHAR)) {
        is_cast_possible = to.is_int_type();
    } else if (from.is_addr_like_type()) {
        is_cast_possible = to.is_int_type() || to.is_addr_like_type();
    } else if (from.is_symbol<sir::EnumDef>()) {
        is_cast_possible = from == to || to.is_int_type();
    } else {
        is_cast_possible = false;
    }

    if (!is_cast_possible) {
        analyzer.report_generator.report_err_cannot_cast(cast_expr);
        return Result::ERROR;
    }

    return Result::SUCCESS;
}

Result ExprAnalyzer::analyze_call_expr(sir::CallExpr &call_expr, sir::Expr &out_expr) {
    Result result = Result::SUCCESS;

    if (auto dot_expr = call_expr.callee.match<sir::DotExpr>()) {
        RESULT_PROPAGATE(analyze(dot_expr->lhs));

        if (dot_expr->rhs.is_error_token()) {
            return Result::ERROR;
        }

        if (sir::DeclBlock *decl_block = dot_expr->lhs.get_decl_block()) {
            RESULT_PROPAGATE(resolve_decl_member(*dot_expr, call_expr.callee, *decl_block));
        } else {
            RESULT_PROPAGATE(resolve_method_call(*dot_expr, call_expr));
        }
    } else {
        RESULT_PROPAGATE(analyze(call_expr.callee));
    }

    if (call_expr.callee.is_symbol<sir::UnionCase>()) {
        return analyze_union_case_literal(call_expr, out_expr);
    }

    sir::ExprCategory callee_category = call_expr.callee.get_category();

    if (callee_category != sir::ExprCategory::VALUE && callee_category != sir::ExprCategory::OVERLOAD_SET) {
        // TODO: Custom error.
        analyzer.report_generator.report_err_expr_category(call_expr.callee, sir::ExprCategory::VALUE);
        return Result::ERROR;
    }

    bool is_method = false;

    if (auto func_type = call_expr.callee.get_type().match<sir::FuncType>()) {
        is_method = !func_type->params.empty() && func_type->params[0].is_self();
    }

    unsigned first_arg_to_analyze = is_method ? 1 : 0;

    for (unsigned i = first_arg_to_analyze; i < call_expr.args.size(); i++) {
        sir::Expr &arg = call_expr.args[i];
        RESULT_MERGE(result, analyze_value_uncoerced(arg));
    }

    RESULT_PROPAGATE(result);

    sir::FuncDef *callee_func_def = nullptr;

    if (auto func_def = call_expr.callee.match_symbol<sir::FuncDef>()) {
        callee_func_def = func_def;
    } else if (auto overload_set = call_expr.callee.match_symbol<sir::OverloadSet>()) {
        // TODO: Generic arguments.
        callee_func_def = OverloadResolver(analyzer).resolve(*overload_set, call_expr.args, {});

        if (!callee_func_def) {
            analyzer.report_generator.report_err_no_matching_overload(call_expr.callee, *overload_set);
            return Result::ERROR;
        }

        analyzer.add_symbol_use(call_expr.callee.as<sir::SymbolExpr>().ast_node, callee_func_def);

        call_expr.callee = analyzer.create<sir::SymbolExpr>({
            .ast_node = nullptr,
            .type = &callee_func_def->type,
            .symbol = callee_func_def,
        });
    }

    if (callee_func_def && callee_func_def->is_generic()) {
        for (unsigned i = first_arg_to_analyze; i < call_expr.args.size(); i++) {
            sir::Expr &arg = call_expr.args[i];

            if (i >= callee_func_def->type.params.size()) {
                RESULT_MERGE(result, ExprFinalizer{analyzer}.finalize(arg));
                continue;
            }

            sir::Expr param_type = callee_func_def->type.params[i].type;

            if (is_non_generic(param_type)) {
                RESULT_MERGE(result, ExprFinalizer{analyzer}.finalize_by_coercion(arg, param_type));
            } else {
                RESULT_MERGE(result, ExprFinalizer{analyzer}.finalize(arg));
            }
        }

        RESULT_PROPAGATE(result);

        std::span<sir::Expr> generic_args;
        GenericArgInference inference{analyzer, call_expr, *callee_func_def};
        RESULT_PROPAGATE(inference.infer(generic_args));

        analyzer.type_substitutions.push_back({
            .ast_node = call_expr.callee.get_ast_node(),
            .params = callee_func_def->generic_params,
            .args = generic_args,
        });

        call_expr.callee = specialize(callee_func_def, generic_args, call_expr.callee.get_ast_node());

        if (callee_func_def->generic_params.back()->kind == sir::GenericParamKind::SEQUENCE) {
            unsigned num_non_sequence_args = callee_func_def->type.params.size() - 1;
            unsigned num_sequence_args = call_expr.args.size() - num_non_sequence_args;

            std::span<sir::Expr> sequence_args = analyzer.allocate_array<sir::Expr>(num_sequence_args);
            for (unsigned i = 0; i < num_sequence_args; i++) {
                sequence_args[i] = call_expr.args[num_non_sequence_args + i];
            }

            std::span<sir::Expr> args = analyzer.allocate_array<sir::Expr>(num_non_sequence_args + 1);
            for (unsigned i = 0; i < num_non_sequence_args; i++) {
                args[i] = call_expr.args[i];
            }

            args[num_non_sequence_args] = analyzer.create<sir::TupleExpr>({
                .ast_node = nullptr,
                .type = generic_args.back(),
                .exprs = sequence_args,
            });

            call_expr.args = args;
        }
    }

    sir::Expr callee_type = analyzer.get_resolved_type(call_expr.callee);
    sir::FuncType *callee_func_type;

    if (auto func_type = callee_type.match<sir::FuncType>()) {
        callee_func_type = func_type;
    } else if (auto closure_type = callee_type.match<sir::ClosureType>()) {
        callee_func_type = &closure_type->func_type;
    } else {
        analyzer.report_generator.report_err_cannot_call(call_expr.callee);
        return Result::ERROR;
    }

    sir::NativeFuncDecl *variadic_native_func_decl = nullptr;
    std::optional<unsigned> first_variadic_arg_index;

    if (auto native_func_decl = call_expr.callee.match_symbol<sir::NativeFuncDecl>()) {
        if (native_func_decl->attrs && native_func_decl->attrs->c_variadic) {
            variadic_native_func_decl = native_func_decl;
            first_variadic_arg_index = native_func_decl->type.params.size();
        }
    }

    if (!first_variadic_arg_index) {
        RESULT_PROPAGATE(finalize_call_expr_args(call_expr, *callee_func_type, callee_func_def));
    } else {
        if (call_expr.args.size() < *first_variadic_arg_index) {
            analyzer.report_generator.report_err_unexpected_arg_count_variadic(
                call_expr,
                *first_variadic_arg_index,
                variadic_native_func_decl
            );

            return Result::ERROR;
        }

        for (unsigned i = 0; i < first_variadic_arg_index; i++) {
            sir::Expr &arg = call_expr.args[i];
            sir::Expr expected_type = callee_func_type->params[i].type;
            RESULT_PROPAGATE(ExprFinalizer{analyzer}.finalize_by_coercion(arg, expected_type));
        }

        for (unsigned i = *first_variadic_arg_index; i < call_expr.args.size(); i++) {
            sir::Expr &arg = call_expr.args[i];
            RESULT_PROPAGATE(ExprFinalizer{analyzer}.finalize(arg));
        }
    }

    call_expr.type = callee_func_type->return_type;

    if (callee_func_def) {
        if (callee_func_def == analyzer.builtin_pointer_to) {
            out_expr = analyzer.create<sir::UnaryExpr>({
                .ast_node = call_expr.ast_node,
                .type = call_expr.type,
                .op = sir::UnaryOp::ADDR,
                .value = call_expr.args[0],
            });

            return Result::SUCCESS;
        } else if (callee_func_def == analyzer.builtin_deinit) {
            out_expr = analyzer.create<sir::DeinitExpr>({
                .ast_node = call_expr.ast_node,
                .type = call_expr.type,
                .value = call_expr.args[0],
                .resource = nullptr,
            });

            return Result::SUCCESS;
        } else if (callee_func_def == analyzer.builtin_atomic_load) {
            out_expr = create_builtin(sir::Builtin::ATOMIC_LOAD, call_expr);
            return Result::SUCCESS;
        } else if (callee_func_def == analyzer.builtin_atomic_store) {
            out_expr = create_builtin(sir::Builtin::ATOMIC_STORE, call_expr);
            return Result::SUCCESS;
        } else if (callee_func_def == analyzer.builtin_atomic_swap) {
            out_expr = create_builtin(sir::Builtin::ATOMIC_SWAP, call_expr);
            return Result::SUCCESS;
        } else if (callee_func_def == analyzer.builtin_atomic_cmpswap) {
            out_expr = create_builtin(sir::Builtin::ATOMIC_CMPSWAP, call_expr);
            return Result::SUCCESS;
        } else if (callee_func_def == analyzer.builtin_atomic_add) {
            out_expr = create_builtin(sir::Builtin::ATOMIC_ADD, call_expr);
            return Result::SUCCESS;
        } else if (callee_func_def == analyzer.builtin_atomic_sub) {
            out_expr = create_builtin(sir::Builtin::ATOMIC_SUB, call_expr);
            return Result::SUCCESS;
        } else if (callee_func_def == analyzer.builtin_atomic_and) {
            out_expr = create_builtin(sir::Builtin::ATOMIC_AND, call_expr);
            return Result::SUCCESS;
        } else if (callee_func_def == analyzer.builtin_atomic_or) {
            out_expr = create_builtin(sir::Builtin::ATOMIC_OR, call_expr);
            return Result::SUCCESS;
        } else if (callee_func_def == analyzer.builtin_atomic_xor) {
            out_expr = create_builtin(sir::Builtin::ATOMIC_XOR, call_expr);
            return Result::SUCCESS;
        } else if (callee_func_def == analyzer.builtin_frame_address) {
            out_expr = create_builtin(sir::Builtin::FRAME_ADDRESS, call_expr);
            return Result::SUCCESS;
        }
    }

    if (auto closure_type = callee_type.match<sir::ClosureType>()) {
        sir::Expr func_ptr = analyzer.create<sir::FieldExpr>({
            .ast_node = nullptr,
            .type = closure_type->underlying_struct->fields[0]->type,
            .base = call_expr.callee,
            .field_index = 0,
        });

        sir::Expr data_ptr = analyzer.create<sir::FieldExpr>({
            .ast_node = nullptr,
            .type = closure_type->underlying_struct->fields[1]->type,
            .base = call_expr.callee,
            .field_index = 2,
        });

        call_expr.callee = analyzer.create<sir::CastExpr>({
            .ast_node = nullptr,
            .type = &closure_type->func_type,
            .value = func_ptr,
        });

        call_expr.args = prepend_arg(data_ptr, call_expr.args);
    }

    return Result::SUCCESS;
}

std::optional<ExprAnalyzer::ResolvedGenericMethod> ExprAnalyzer::resolve_generic_method_call(
    sir::GenericParam &generic_param,
    std::string_view name
) {
    std::vector<sir::Expr> components;
    components.assign(generic_param.constraint.components.begin(), generic_param.constraint.components.end());

    if (sir::TypeNarrowing *narrowing = analyzer.find_type_narrowing(generic_param)) {
        components.push_back(narrowing->constraint);
    }

    std::optional<sir::Concrete<sir::ProtoDef>> concrete_proto;
    sir::Symbol symbol = nullptr;
    sir::FuncType *func_type = nullptr;

    for (sir::Expr component : components) {
        concrete_proto = component.match_concrete<sir::ProtoDef>();
        if (!concrete_proto) {
            continue;
        }

        sir::Symbol candidate = concrete_proto->def->block.symbol_table->look_up_local(name);

        if (auto func_decl = candidate.match<sir::FuncDecl>()) {
            if (func_decl->is_method()) {
                symbol = candidate;
                func_type = &func_decl->type;
                break;
            }
        } else if (auto func_def = candidate.match<sir::FuncDef>()) {
            if (func_def->is_method()) {
                symbol = candidate;
                func_type = &func_def->type;
                break;
            }
        }
    }

    if (!symbol) {
        return {};
    }

    func_type = analyzer.create(*func_type);

    if (concrete_proto->is_specialization()) {
        sir::Specializer specializer{analyzer.mod->trivial_arena, *concrete_proto};
        func_type = specializer.specialize_func_type(*func_type);
    }

    // TODO: generics
    if (auto pseudo_type = func_type->return_type.match<sir::PseudoType>()) {
        if (pseudo_type->kind == sir::PseudoTypeKind::SELF_TYPE) {
            func_type->return_type = analyzer.create<sir::SymbolExpr>({
                .ast_node = nullptr,
                .type = nullptr,
                .symbol = &generic_param,
            });
        }
    }

    return ResolvedGenericMethod{symbol, func_type, concrete_proto->def};
}

Result ExprAnalyzer::analyze_union_case_literal(sir::CallExpr &call_expr, sir::Expr &out_expr) {
    Result result = Result::SUCCESS;
    Result partial_result;

    sir::UnionCase &union_case = call_expr.callee.as_symbol<sir::UnionCase>();

    for (unsigned i = 0; i < call_expr.args.size(); i++) {
        sir::Expr expected_type = union_case.fields[i].type;

        partial_result = analyze_value(call_expr.args[i], expected_type);
        if (partial_result != Result::SUCCESS) {
            result = Result::ERROR;
        }
    }

    if (result != Result::SUCCESS) {
        return Result::ERROR;
    }

    out_expr = analyzer.create(
        sir::UnionCaseLiteral{
            .ast_node = nullptr,
            .type = call_expr.callee,
            .args = call_expr.args,
        }
    );

    return Result::SUCCESS;
}

Result ExprAnalyzer::analyze_static_array_type(sir::StaticArrayType &static_array_type) {
    Result result = Result::SUCCESS;

    RESULT_MERGE(result, analyze_type(static_array_type.base_type));
    RESULT_MERGE(result, analyze_value(static_array_type.length));
    RESULT_PROPAGATE(result);

    if (sir::ResourceGenerator::is_resource(static_array_type.base_type)) {
        analyzer.report_generator.report_err_resource_array_unsupported(static_array_type);
        return Result::ERROR;
    }

    ConstEvaluator::Output length_evaluated =
        ConstEvaluator{analyzer, ConstEvaluator::Usage::OTHER}.evaluate(static_array_type.length);

    RESULT_PROPAGATE(length_evaluated.result);

    // TODO: Maybe only allow unsigned types as array lengths?
    // This requires better literal coercion though, so int literals can be coerced to
    // unsigned integers for array lengths.

    if (auto int_literal = length_evaluated.expr.match<sir::IntLiteral>()) {
        if (int_literal->value < 0) {
            analyzer.report_generator.report_err_negative_array_length(static_array_type.length, int_literal->value);
            return Result::ERROR;
        }
    } else {
        analyzer.report_generator.report_err_unexpected_array_length_type(static_array_type.length);
        return Result::ERROR;
    }

    static_array_type.length = length_evaluated.expr;
    return result;
}

Result ExprAnalyzer::analyze_func_type(sir::FuncType &func_type) {
    Result result = Result::SUCCESS;

    for (sir::Param &param : func_type.params) {
        RESULT_MERGE(result, analyze_type(param.type));
    }

    RESULT_MERGE(result, analyze_type(func_type.return_type));
    return result;
}

Result ExprAnalyzer::analyze_optional_type(sir::OptionalType &optional_type, sir::Expr &out_expr) {
    RESULT_PROPAGATE(analyze_type(optional_type.base_type));

    std::span<sir::Expr> generic_args = analyzer.create_array({optional_type.base_type});
    out_expr = specialize(analyzer.std_optional_def, generic_args, optional_type.ast_node);

    return Result::SUCCESS;
}

Result ExprAnalyzer::analyze_result_type(sir::ResultType &result_type, sir::Expr &out_expr) {
    Result result = Result::SUCCESS;

    RESULT_MERGE(result, analyze_type(result_type.value_type));
    RESULT_MERGE(result, analyze_type(result_type.error_type));
    RESULT_PROPAGATE(result);

    sir::StructDef &struct_def = *analyzer.std_result_def;
    std::span<sir::Expr> generic_args = analyzer.create_array({result_type.value_type, result_type.error_type});
    out_expr = specialize(&struct_def, generic_args, result_type.ast_node);

    return Result::SUCCESS;
}

Result ExprAnalyzer::analyze_array_type(sir::ArrayType &array_type, sir::Expr &out_expr) {
    RESULT_PROPAGATE(analyze_type(array_type.base_type));

    std::span<sir::Expr> generic_args = analyzer.create_array<sir::Expr>({array_type.base_type});
    out_expr = specialize(analyzer.std_array_def, generic_args, array_type.ast_node);

    return Result::SUCCESS;
}

Result ExprAnalyzer::analyze_map_type(sir::MapType &map_type, sir::Expr &out_expr) {
    Result result = Result::SUCCESS;

    RESULT_MERGE(result, analyze_type(map_type.key_type));
    RESULT_MERGE(result, analyze_type(map_type.value_type));
    RESULT_PROPAGATE(result);

    std::span<sir::Expr> generic_args = analyzer.create_array({map_type.key_type, map_type.value_type});
    out_expr = specialize(analyzer.std_map_def, generic_args, map_type.ast_node);

    return Result::SUCCESS;
}

Result ExprAnalyzer::analyze_closure_type(sir::ClosureType &closure_type) {
    closure_type.underlying_struct = analyzer.std_closure_def;
    return analyze_func_type(closure_type.func_type);
}

Result ExprAnalyzer::analyze_reference_type(sir::ReferenceType &reference_type) {
    return analyze_type(reference_type.base_type);
}

Result ExprAnalyzer::analyze_range_expr(sir::RangeExpr &range_expr) {
    Result result = Result::SUCCESS;

    RESULT_MERGE(result, analyze_uncoerced(range_expr.lhs));
    RESULT_MERGE(result, analyze_uncoerced(range_expr.rhs));
    RESULT_PROPAGATE(result);

    std::array<sir::Expr *, 2> values{&range_expr.lhs, &range_expr.rhs};
    return ExprFinalizer{analyzer}.finalize_group(values);
}

Result ExprAnalyzer::analyze_if_expr(sir::IfExpr &if_expr) {
    // TODO: Coercion.

    bool is_used = !(flags & UNUSED);

    for (sir::IfCondBranch &cond_branch : if_expr.cond_branches) {
        ExprAnalyzer cond_analyzer{analyzer};
        Result result = cond_analyzer.analyze_value(cond_branch.condition);

        if (result == Result::SUCCESS) {
            sir::Expr type = analyzer.get_resolved_type(cond_branch.condition);

            if (!type.is_primitive_type(sir::Primitive::BOOL)) {
                analyzer.report_generator.report_err_expected_bool(cond_branch.condition);
            }
        }

        sir::Block &block = *cond_branch.block;
        StmtContext stmt_context{.is_used = is_used, .type_narrowing = cond_analyzer.type_narrowing};
        StmtAnalyzer{analyzer}.analyze_block(block, stmt_context);
    }

    if (if_expr.else_branch) {
        sir::Block &block = *if_expr.else_branch->block;
        StmtContext stmt_context{.is_used = is_used};
        StmtAnalyzer{analyzer}.analyze_block(block, stmt_context);
    }

    if (is_used) {
        Result result = Result::SUCCESS;
        std::vector<sir::Expr *> values;

        for (sir::IfCondBranch &cond_branch : if_expr.cond_branches) {
            sir::Block &block = *cond_branch.block;

            if (block.stmts.empty()) {
                analyzer.report_generator.report_err_if_expr_branch_no_value(block);
                result = Result::ERROR;
            } else {
                if (auto expr_stmt = block.stmts.back().match<sir::Expr>()) {
                    values.push_back(expr_stmt);
                } else {
                    analyzer.report_generator.report_err_if_expr_branch_no_value(block.stmts.back());
                    result = Result::ERROR;
                }
            }
        }

        if (if_expr.else_branch) {
            sir::Block &block = *if_expr.else_branch->block;

            if (block.stmts.empty()) {
                analyzer.report_generator.report_err_if_expr_branch_no_value(block);
                result = Result::ERROR;
            } else {
                if (auto expr_stmt = block.stmts.back().match<sir::Expr>()) {
                    values.push_back(expr_stmt);
                } else {
                    analyzer.report_generator.report_err_if_expr_branch_no_value(block.stmts.back());
                    result = Result::ERROR;
                }
            }
        } else {
            analyzer.report_generator.report_err_if_expr_missing_else(if_expr);
            result = Result::ERROR;
        }

        RESULT_MERGE(result, ExprFinalizer{analyzer}.finalize_group(values));
        RESULT_PROPAGATE(result);

        if_expr.type = values[0]->get_type();
    }

    return Result::SUCCESS;
}

Result ExprAnalyzer::analyze_return_expr(sir::ReturnExpr &return_expr) {
    sir::FuncDef &func_def = analyzer.get_decl().as<sir::FuncDef>();
    sir::Expr return_type = func_def.type.return_type;

    return_expr.type = analyzer.create<sir::NeverType>({.ast_node = nullptr});

    if (return_expr.value) {
        // TODO: Also generate an appropriate error if the function returns `void`.
        ExprAnalyzer(analyzer).analyze_value(return_expr.value, return_type);
    } else {
        if (auto result_type = return_type.match_specialization(*analyzer.std_result_def)) {
            if (result_type->generic_args[0].is_primitive_type(sir::Primitive::VOID)) {
                return_expr.value = sir::create_result_success_void(*analyzer.mod, *result_type);
                return Result::SUCCESS;
            }
        }

        if (!return_type.is_primitive_type(sir::Primitive::VOID)) {
            analyzer.report_generator.report_err_return_missing_value(return_expr, return_type);
        }
    }

    if (auto unary_expr = return_expr.value.match<sir::UnaryExpr>()) {
        if (unary_expr->op != sir::UnaryOp::ADDR || !unary_expr->type.is<sir::ReferenceType>()) {
            return Result::SUCCESS;
        }

        ExprProperties props = ExprPropertyAnalyzer().analyze(unary_expr->value);

        if (props.is_temporary) {
            analyzer.report_generator.report_err_return_ref_tmp(unary_expr->value);
        } else if (auto symbol_expr = props.base_value.match<sir::SymbolExpr>()) {
            bool is_local = false;

            if (auto local = symbol_expr->symbol.match<sir::Local>()) {
                is_local = !local->type.is<sir::ReferenceType>();
            } else if (auto param = symbol_expr->symbol.match<sir::Param>()) {
                is_local = !param->type.is<sir::ReferenceType>();
            }

            if (is_local) {
                analyzer.report_generator.report_err_return_ref_local(unary_expr->value, symbol_expr->symbol);
            }
        }
    }

    return Result::SUCCESS;
}

Result ExprAnalyzer::analyze_try_expr(sir::TryExpr &try_expr) {
    RESULT_PROPAGATE(analyze(try_expr.value));

    sir::Expr value_type = try_expr.value.get_type();
    auto value_result_def = value_type.match_specialization(*analyzer.std_result_def);

    if (!value_result_def) {
        analyzer.report_generator.report_err_cannot_use_in_try_expr(try_expr.value);
        return Result::ERROR;
    }

    sir::Expr error_type = value_result_def->generic_args[1];
    sir::FuncDef *func_def = analyzer.get_decl().match<sir::FuncDef>();

    if (!func_def) {
        analyzer.report_generator.report_err_try_expr_not_allowed(try_expr);
        return Result::ERROR;
    }

    if (try_expr.except_branch) {
        sir::Block &block = *try_expr.except_branch->block;

        sir::Local &local = try_expr.except_branch->local;
        local.type = error_type;
        analyzer.add_symbol_def(&local);
        block.symbol_table->insert_local(local.name.value, &local);

        StmtContext stmt_context{.is_used = true};
        StmtAnalyzer{analyzer}.analyze_block(block, stmt_context);
    } else if (try_expr.else_branch) {
        sir::Block &block = *try_expr.else_branch->block;

        StmtContext stmt_context{.is_used = true};
        StmtAnalyzer{analyzer}.analyze_block(block, stmt_context);
    } else {
        sir::Expr return_type = func_def->type.return_type;
        auto return_result_def = return_type.match_specialization(*analyzer.std_result_def);

        if (!return_result_def) {
            analyzer.report_generator.report_err_try_expr_return_type_not_result(try_expr, *func_def);
            return Result::ERROR;
        }

        sir::Expr return_error = return_result_def->generic_args[1];

        if (error_type != return_error) {
            analyzer.report_generator
                .report_err_try_expr_return_error_mismatch(try_expr, error_type, return_error, *func_def);
            return Result::ERROR;
        }

        try_expr.return_type = return_type;
    }

    try_expr.type = value_result_def->generic_args[0];

    if (try_expr.except_branch || try_expr.else_branch) {
        sir::Block *block;

        if (try_expr.except_branch) {
            block = try_expr.except_branch->block;
        } else if (try_expr.else_branch) {
            block = try_expr.else_branch->block;
        } else {
            ASSERT_UNREACHABLE;
        }

        if (block->stmts.empty()) {
            analyzer.report_generator.report_err_if_expr_branch_no_value(*block);
            return Result::ERROR;
        } else {
            if (auto expr_stmt = block->stmts.back().match<sir::Expr>()) {
                ExprFinalizer{analyzer}.finalize_by_coercion(*expr_stmt, try_expr.type);
            } else {
                analyzer.report_generator.report_err_if_expr_branch_no_value(block->stmts.back());
                return Result::ERROR;
            }
        }
    }

    return Result::SUCCESS;
}

void ExprAnalyzer::analyze_tuple_expr(sir::TupleExpr &tuple_expr) {
    ASSERT(!tuple_expr.exprs.empty());

    for (sir::Expr &expr : tuple_expr.exprs) {
        analyze_uncoerced(expr);
    }

    if (tuple_expr.exprs[0].is_type()) {
        return;
    }

    std::span<sir::Expr> types = analyzer.allocate_array<sir::Expr>(tuple_expr.exprs.size());

    for (unsigned i = 0; i < tuple_expr.exprs.size(); i++) {
        types[i] = analyzer.get_resolved_type(tuple_expr.exprs[i]);
    }

    tuple_expr.type = analyzer.create<sir::TupleExpr>({
        .ast_node = nullptr,
        .type = nullptr,
        .exprs = types,
    });
}

Result ExprAnalyzer::analyze_ident_expr(sir::IdentExpr &ident_expr, sir::Expr &out_expr) {
    // TODO: Add custom error message for using `self` outside of a method.

    if (ident_expr.is_completion_token()) {
        return analyze_completion_token();
    }

    SymbolLookupResult lookup_result = analyzer.symbol_ctx.look_up(ident_expr);
    sir::Symbol symbol = lookup_result.symbol;

    if (lookup_result.kind == SymbolLookupResult::Kind::ERROR) {
        out_expr = sir::create_error_value(analyzer.get_mod(), ident_expr.ast_node);
        return Result::ERROR;
    }

    if (!symbol.is<sir::OverloadSet>()) {
        analyzer.add_symbol_use(ident_expr.ast_node, symbol);
    }

    if (lookup_result.kind == SymbolLookupResult::Kind::CAPTURED) {
        ClosureContext &closure_ctx = *lookup_result.closure_ctx;

        if (std::optional<unsigned> capture_index = closure_ctx.try_capture(symbol)) {
            out_expr = analyzer.builder.create_capture_access(closure_ctx, *capture_index, ident_expr.ast_node);
            return Result::SUCCESS;
        }
    }

    if (flags & ANALYZE_SYMBOL_INTERFACES) {
        RESULT_PROPAGATE(analyzer.ensure_interface_analyzed(symbol, ident_expr.ast_node));
    }

    out_expr = analyzer.create<sir::SymbolExpr>({
        .ast_node = ident_expr.ast_node,
        .type = symbol.get_type(),
        .symbol = symbol,
    });

    return Result::SUCCESS;
}

Result ExprAnalyzer::analyze_star_expr(sir::StarExpr &star_expr, sir::Expr &out_expr) {
    RESULT_PROPAGATE(analyze(star_expr.value));

    sir::ExprCategory expr_category = star_expr.value.get_category();

    if (expr_category == sir::ExprCategory::TYPE || expr_category == sir::ExprCategory::PROTO) {
        out_expr = analyzer.create<sir::PointerType>({
            .ast_node = star_expr.ast_node,
            .base_type = star_expr.value,
        });
    } else {
        sir::Expr value_type = analyzer.get_resolved_type(star_expr.value);

        if (auto concrete_struct = value_type.match_concrete<sir::StructDef>()) {
            std::string_view impl_name = sir::MagicMethods::look_up(sir::UnaryOp::DEREF);
            sir::Symbol symbol = concrete_struct->def->block.symbol_table->look_up_local(impl_name);

            if (!symbol) {
                analyzer.report_generator.report_err_operator_overload_not_found(star_expr);
                return Result::ERROR;
            }

            std::span<sir::Expr> call_args = analyzer.create_array<sir::Expr>({star_expr.value});
            return analyze_operator_overload_call(symbol, call_args, out_expr, concrete_struct->generic_args);
        }

        if (auto pointer_type = value_type.match<sir::PointerType>()) {
            out_expr = analyzer.create<sir::UnaryExpr>({
                .ast_node = star_expr.ast_node,
                .type = pointer_type->base_type,
                .op = sir::UnaryOp::DEREF,
                .value = star_expr.value,
            });
        } else if (auto reference_type = value_type.match<sir::ReferenceType>()) {
            out_expr = analyzer.create<sir::UnaryExpr>({
                .ast_node = star_expr.ast_node,
                .type = reference_type->base_type,
                .op = sir::UnaryOp::DEREF,
                .value = star_expr.value,
            });
        } else {
            analyzer.report_generator.report_err_cannot_deref(star_expr.value);
            return Result::ERROR;
        }
    }

    return Result::SUCCESS;
}

Result ExprAnalyzer::analyze_bracket_expr(sir::BracketExpr &bracket_expr, sir::Expr &out_expr) {
    Result result = Result::SUCCESS;

    ExprAnalyzer lhs_analyzer{analyzer, DONT_RESOLVE_TYPE_ALIASES};
    RESULT_PROPAGATE(lhs_analyzer.analyze(bracket_expr.lhs));

    if (auto symbol_expr = bracket_expr.lhs.match<sir::SymbolExpr>()) {
        sir::Symbol symbol = symbol_expr->symbol;
        std::span<sir::GenericParam *> generic_params = symbol.get_generic_params();

        if (!generic_params.empty()) {
            for (sir::Expr &expr : bracket_expr.rhs) {
                RESULT_MERGE(result, ExprAnalyzer{analyzer}.analyze_type(expr));
            }

            RESULT_PROPAGATE(result);

            if (bracket_expr.rhs.size() != generic_params.size()) {
                analyzer.report_generator.report_err_unexpected_generic_arg_count(bracket_expr, symbol);
                return Result::ERROR;
            }

            analyzer.type_substitutions.push_back({
                .ast_node = nullptr,
                .params = generic_params,
                .args = bracket_expr.rhs,
            });

            out_expr = specialize(symbol, bracket_expr.rhs, bracket_expr.ast_node);
            resolve_type_aliases(out_expr);
            return Result::SUCCESS;
        }
    }

    for (sir::Expr &expr : bracket_expr.rhs) {
        RESULT_MERGE(result, ExprAnalyzer{analyzer}.analyze(expr));
    }

    RESULT_PROPAGATE(result);

    sir::Expr lhs_type = analyzer.get_resolved_type(bracket_expr.lhs);

    if (auto pointer_type = lhs_type.match<sir::PointerType>()) {
        return analyze_index_expr(bracket_expr, pointer_type->base_type, out_expr);
    } else if (auto static_array_type = lhs_type.match<sir::StaticArrayType>()) {
        return analyze_index_expr(bracket_expr, static_array_type->base_type, out_expr);
    } else if (auto concrete_struct = lhs_type.match_concrete<sir::StructDef>()) {
        sir::StructDef &struct_def = *concrete_struct->def;

        ExprProperties properties = ExprPropertyAnalyzer().analyze(bracket_expr.lhs);
        bool is_mutable = properties.mutability == Mutability::MUTABLE;

        std::string_view symbol_name = is_mutable ? sir::MagicMethods::OP_MUT_INDEX : sir::MagicMethods::OP_INDEX;
        sir::Symbol symbol = struct_def.block.symbol_table->look_up(symbol_name);

        // If the value is mutable, also try the operator overload for immutable indexing.
        if (!symbol && is_mutable) {
            symbol = struct_def.block.symbol_table->look_up(sir::MagicMethods::OP_INDEX);
        }

        if (!symbol) {
            analyzer.report_generator.report_err_operator_overload_not_found(bracket_expr, is_mutable);
            return Result::ERROR;
        }

        std::span<sir::Expr> call_args = analyzer.allocate_array<sir::Expr>(bracket_expr.rhs.size() + 1);
        call_args[0] = bracket_expr.lhs;

        for (unsigned i = 0; i < bracket_expr.rhs.size(); i++) {
            call_args[i + 1] = bracket_expr.rhs[i];
        }

        result = analyze_operator_overload_call(symbol, call_args, out_expr, concrete_struct->generic_args);
        return result;
    } else {
        analyzer.report_generator.report_err_expected_generic_or_indexable(bracket_expr.lhs);
        return Result::ERROR;
    }
}

Result ExprAnalyzer::analyze_dot_expr(sir::DotExpr &dot_expr, sir::Expr &out_expr) {
    if (!dot_expr.lhs) {
        return Result::SUCCESS;
    }

    RESULT_PROPAGATE(analyze(dot_expr.lhs));

    if (analyzer.mode == Mode::COMPLETION && dot_expr.rhs.is_completion_token()) {
        analyzer.completion_context = CompleteAfterDot{
            .lhs = dot_expr.lhs,
        };

        return Result::SUCCESS;
    }

    if (dot_expr.rhs.is_error_token()) {
        return Result::ERROR;
    }

    if (sir::DeclBlock *decl_block = dot_expr.lhs.get_decl_block()) {
        return resolve_decl_member(dot_expr, out_expr, *decl_block);
    } else {
        return resolve_field(dot_expr, out_expr);
    }
}

Result ExprAnalyzer::analyze_type_check_expr(sir::TypeCheckExpr &type_check_expr) {
    Result result = Result::SUCCESS;

    RESULT_MERGE(result, ExprAnalyzer{analyzer}.analyze_type(type_check_expr.type_to_check));
    RESULT_MERGE(result, ExprAnalyzer{analyzer}.analyze(type_check_expr.constraint));
    RESULT_PROPAGATE(result);

    type_check_expr.type = sir::create_primitive_type(*analyzer.mod, sir::Primitive::BOOL);

    if (auto generic_param = type_check_expr.type_to_check.match_symbol<sir::GenericParam>()) {
        type_narrowing = sir::TypeNarrowing{
            .generic_param = generic_param,
            .constraint = type_check_expr.constraint,
        };
    }

    return Result::SUCCESS;
}

Result ExprAnalyzer::analyze_meta_access(sir::MetaAccess &meta_access) {
    return analyze(meta_access.expr);
}

Result ExprAnalyzer::analyze_meta_field_expr(sir::MetaFieldExpr &meta_field_expr, bool in_call /* = false */) {
    sir::Expr &base = meta_field_expr.base.as<sir::MetaAccess>().expr;

    Result result = analyze(base);
    RESULT_PROPAGATE(result);

    if (meta_field_expr.field.value == "size") {
        meta_field_expr.type = sir::create_primitive_type(analyzer.get_mod(), sir::Primitive::USIZE);
    } else if (meta_field_expr.field.value == "name") {
        meta_field_expr.type = analyzer.create<sir::PointerType>({
            .ast_node = nullptr,
            .base_type = sir::create_primitive_type(analyzer.get_mod(), sir::Primitive::U8),
        });
    } else if (utils::is_one_of(
                   meta_field_expr.field.value,
                   {"is_pointer", "is_static_array", "is_tuple", "is_struct", "is_enum"}
               )) {
        meta_field_expr.type = sir::create_primitive_type(analyzer.get_mod(), sir::Primitive::BOOL);
    } else if (meta_field_expr.field.value == "variants") {
        sir::Expr string_type = analyzer.create<sir::PointerType>({
            .ast_node = nullptr,
            .base_type = sir::create_primitive_type(analyzer.get_mod(), sir::Primitive::U8),
        });

        sir::Expr tuple_type = analyzer.create<sir::TupleExpr>({
            .ast_node = nullptr,
            .type = nullptr,
            .exprs = analyzer.create_array({string_type, base}),
        });

        sir::Expr array_length = analyzer.create<sir::MetaFieldExpr>({
            .ast_node = nullptr,
            .type = sir::create_primitive_type(analyzer.get_mod(), sir::Primitive::USIZE),
            .base = meta_field_expr.base,
            .field{
                .ast_node = nullptr,
                .value = "num_variants",
            },
        });

        meta_field_expr.type = analyzer.create<sir::StaticArrayType>({
            .ast_node = nullptr,
            .base_type = tuple_type,
            .length = array_length,
        });
    } else if (meta_field_expr.field.value == "num_variants") {
        meta_field_expr.type = sir::create_primitive_type(analyzer.get_mod(), sir::Primitive::USIZE);
    } else if (meta_field_expr.field.value == "fields") {
        meta_field_expr.type = nullptr;
    } else if (!in_call) {
        analyzer.report_generator.report_err_invalid_meta_field(meta_field_expr);
        return Result::ERROR;
    }

    return Result::SUCCESS;
}

Result ExprAnalyzer::analyze_meta_call_expr(sir::MetaCallExpr &meta_call_expr, sir::Expr &out_expr) {
    if (flags & DONT_EVAL_META_EXPRS) {
        return MetaExprEvaluator(analyzer).evaluate(meta_call_expr, out_expr);
    }

    Result result = Result::SUCCESS;

    sir::MetaFieldExpr &meta_field_expr = meta_call_expr.callee.as<sir::MetaFieldExpr>();
    RESULT_PROPAGATE(analyze_meta_field_expr(meta_field_expr, true));

    for (sir::Expr &arg : meta_call_expr.args) {
        RESULT_MERGE(result, analyze(arg));
    }

    RESULT_PROPAGATE(result);

    analyzer.report_generator.report_err_invalid_meta_method(meta_call_expr);
    return Result::ERROR;
}

Result ExprAnalyzer::analyze_completion_token() {
    if (analyzer.is_in_stmt_block()) {
        analyzer.completion_context = CompleteInBlock{.block = &analyzer.get_block()};
    } else if (analyzer.is_in_decl()) {
        analyzer.completion_context = CompleteInDeclBlock{.decl_block = &analyzer.get_decl_block()};
    } else {
        analyzer.completion_context = CompleteInDeclBlock{.decl_block = &analyzer.get_mod().block};
    }

    // Return an error so as not to continue analysing expressions that contain
    // a completion token and cannot be valid anyway.
    return Result::ERROR;
}

Result ExprAnalyzer::analyze_index_expr(sir::BracketExpr &bracket_expr, sir::Expr base_type, sir::Expr &out_expr) {
    if (bracket_expr.rhs.size() == 0) {
        analyzer.report_generator.report_err_expected_index(bracket_expr);
        return Result::ERROR;
    } else if (bracket_expr.rhs.size() > 1) {
        analyzer.report_generator.report_err_too_many_indices(bracket_expr);
        return Result::ERROR;
    }

    out_expr = analyzer.create<sir::IndexExpr>({
        .ast_node = bracket_expr.ast_node,
        .type = base_type,
        .base = bracket_expr.lhs,
        .index = create_isize_cast(bracket_expr.rhs[0]),
    });

    return Result::SUCCESS;
}

Result ExprAnalyzer::analyze_operator_overload_call(
    sir::Symbol symbol,
    std::span<sir::Expr> args,
    sir::Expr &inout_expr,
    std::span<sir::Expr> generic_args /* = {} */
) {
    sir::FuncDef *impl;

    if (auto func_def = symbol.match<sir::FuncDef>()) {
        impl = func_def;
    } else if (auto overload_set = symbol.match<sir::OverloadSet>()) {
        impl = OverloadResolver{analyzer}.resolve(*overload_set, args, generic_args);

        if (!impl) {
            analyzer.report_generator.report_err_no_matching_overload(inout_expr, *overload_set);
            return Result::ERROR;
        }
    } else {
        ASSERT_UNREACHABLE;
    }

    sir::Concrete<sir::FuncDef> concrete_func{
        .def = impl,
        .generic_args = generic_args,
    };

    return analyze_operator_overload_call(concrete_func, args, inout_expr);
}

Result ExprAnalyzer::analyze_operator_overload_call(
    sir::Concrete<sir::FuncDef> concrete_func,
    std::span<sir::Expr> args,
    sir::Expr &inout_expr
) {
    sir::FuncDef &func_def = *concrete_func.def;
    ASSERT(!(func_def.type.params[0].attrs && func_def.type.params[0].attrs->byval));

    // FIXME
    // analyzer.add_symbol_use(inout_expr.get_ast_node(), impl);

    sir::CallExpr *call_expr = sir::create_call(analyzer.get_mod(), concrete_func, args);
    call_expr->ast_node = inout_expr.get_ast_node();

    sir::FuncType &func_type = call_expr->callee.get_type().as<sir::FuncType>();
    RESULT_PROPAGATE(finalize_call_expr_args(*call_expr, func_type, &func_def));

    inout_expr = call_expr;
    return Result::SUCCESS;
}

Result ExprAnalyzer::resolve_decl_member(sir::DotExpr &dot_expr, sir::Expr &out_expr, sir::DeclBlock &block) {
    sir::SymbolTable &symbol_table = *block.symbol_table;
    SymbolLookupResult lookup_result = analyzer.symbol_ctx.look_up_rhs_local(dot_expr, symbol_table);

    if (lookup_result.symbol) {
        analyzer.add_symbol_use(dot_expr.rhs.ast_node, lookup_result.symbol);

        if (auto specialize_expr = dot_expr.lhs.match<sir::SpecializeExpr>()) {
            sir::Specializer specializer{
                analyzer.mod->trivial_arena,
                specialize_expr->symbol.get_generic_params(),
                specialize_expr->args,
            };

            out_expr = analyzer.create<sir::SpecializeExpr>({
                .ast_node = dot_expr.ast_node,
                .type = specializer.specialize_expr(lookup_result.symbol.get_type()),
                .symbol = lookup_result.symbol,
                .args = specialize_expr->args,
            });
        } else {
            out_expr = analyzer.create<sir::SymbolExpr>({
                .ast_node = dot_expr.ast_node,
                .type = lookup_result.symbol.get_type(),
                .symbol = lookup_result.symbol,
            });
        }

        return Result::SUCCESS;
    }

    if (auto mod = dot_expr.lhs.match_symbol<sir::Module>()) {
        ModulePath sub_mod_path = mod->path;
        sub_mod_path.append(dot_expr.rhs.value);
        sir::Module *sub_mod = analyzer.sir_unit.mods_by_path[sub_mod_path];

        if (sub_mod) {
            analyzer.add_symbol_use(dot_expr.rhs.ast_node, sub_mod);

            out_expr = analyzer.create<sir::SymbolExpr>({
                .ast_node = dot_expr.ast_node,
                .type = nullptr,
                .symbol = sub_mod,
            });

            return Result::SUCCESS;
        }
    }

    out_expr = sir::create_error_value(analyzer.get_mod(), dot_expr.ast_node);
    analyzer.report_generator.report_err_symbol_not_found(dot_expr.rhs);
    return Result::ERROR;
}

Result ExprAnalyzer::resolve_field(sir::DotExpr &dot_expr, sir::Expr &out_expr) {
    sir::Expr base = dot_expr.lhs;
    sir::Expr base_type = analyzer.get_resolved_type(base);

    std::optional<ResolvedField> field;

    while (true) {
        if (auto concrete_struct = base_type.match_concrete<sir::StructDef>()) {
            field = resolve_struct_field(*concrete_struct, dot_expr.rhs.value);
        } else if (auto union_case = base_type.match_symbol<sir::UnionCase>()) {
            field = resolve_union_case_field(*union_case, dot_expr.rhs.value);
        } else if (auto tuple_type = base_type.match<sir::TupleExpr>()) {
            field = resolve_tuple_field(*tuple_type, dot_expr.rhs.value);
        } else if (auto static_array_type = base_type.match<sir::StaticArrayType>()) {
            if (dot_expr.rhs.value == "length") {
                out_expr = static_array_type->length;
                return Result::SUCCESS;
            }
        } else if (auto pointer_type = base_type.match<sir::PointerType>()) {
            if (!pointer_type->base_type.match_concrete<sir::ProtoDef>()) {
                base = analyzer.builder.create_deref_expr(base, *pointer_type);
                base_type = pointer_type->base_type;
                continue;
            }
        } else if (auto reference_type = base_type.match<sir::ReferenceType>()) {
            base = analyzer.builder.create_deref_expr(base, *reference_type);
            base_type = reference_type->base_type;
            continue;
        } else {
            analyzer.report_generator.report_err_no_members(dot_expr);
            return Result::ERROR;
        }

        if (field) {
            break;
        }

        if (auto concrete_struct = base_type.match_concrete<sir::StructDef>()) {
            sir::SymbolTable &symbol_table = *concrete_struct->def->block.symbol_table;

            if (auto func_def = symbol_table.look_up_local(sir::MagicMethods::OP_DEREF)) {
                sir::Concrete<sir::FuncDef> func{&func_def.as<sir::FuncDef>(), concrete_struct->generic_args};
                base = analyzer.builder.create_method_call(base, func, dot_expr.ast_node);
                base_type = base.get_type();
                continue;
            }
        }

        analyzer.report_generator.report_err_no_field(dot_expr.rhs, base_type);
        return Result::ERROR;
    }

    out_expr = analyzer.create<sir::FieldExpr>({
        .ast_node = dot_expr.ast_node,
        .type = field->type,
        .base = base,
        .field_index = field->index,
    });

    if (field->symbol) {
        analyzer.add_symbol_use(dot_expr.rhs.ast_node, field->symbol);
    }

    return Result::SUCCESS;
}

std::optional<ExprAnalyzer::ResolvedField> ExprAnalyzer::resolve_struct_field(
    sir::Concrete<sir::StructDef> struct_,
    std::string_view name
) {
    sir::StructField *field = struct_.def->find_field(name);
    if (!field) {
        return {};
    }

    sir::Expr type = field->type;

    if (!struct_.generic_args.empty()) {
        sir::Specializer specializer{analyzer.mod->trivial_arena, struct_};
        type = specializer.specialize_expr(type);
    }

    return ResolvedField{
        .index = field->index,
        .type = type,
        .symbol = field,
    };
}

std::optional<ExprAnalyzer::ResolvedField> ExprAnalyzer::resolve_union_case_field(
    sir::UnionCase &union_case,
    std::string_view name
) {
    std::optional<unsigned> index = union_case.find_field(name);
    if (!index) {
        return {};
    }

    sir::UnionCaseField &field = union_case.fields[*index];

    return ResolvedField{
        .index = *index,
        .type = field.type,
        .symbol = nullptr, // TODO: &field
    };
}

std::optional<ExprAnalyzer::ResolvedField> ExprAnalyzer::resolve_tuple_field(
    sir::TupleExpr &tuple_type,
    std::string_view name
) {
    std::optional<std::uint64_t> parsed = utils::parse_u64(name);
    if (!parsed) {
        return {};
    }

    unsigned index = static_cast<unsigned>(*parsed);
    if (index >= tuple_type.exprs.size()) {
        return {};
    }

    return ResolvedField{
        .index = index,
        .type = tuple_type.exprs[index],
        .symbol = nullptr,
    };
}

Result ExprAnalyzer::resolve_method_call(sir::DotExpr &dot_expr, sir::CallExpr &out_call_expr) {
    sir::Expr base = dot_expr.lhs;
    sir::Expr base_type = analyzer.get_resolved_type(base);

    std::optional<ResolvedMethod> method;

    while (true) {
        if (auto concrete_struct = base_type.match_concrete<sir::StructDef>()) {
            method = resolve_struct_method(*concrete_struct, dot_expr.rhs.value);
        } else if (auto concrete_union = base_type.match_concrete<sir::UnionDef>()) {
            method = resolve_union_method(*concrete_union, dot_expr.rhs.value);
        } else if (auto concrete_proto = base_type.match_proto_ptr()) {
            sir::ProtoDef &proto_def = *concrete_proto->def;

            if (sir::Symbol symbol = proto_def.block.symbol_table->look_up_local(dot_expr.rhs.value)) {
                if (!is_method(symbol)) {
                    analyzer.report_generator.report_err_not_a_method(dot_expr.rhs, symbol, proto_def.ident.value);
                    return Result::ERROR;
                }

                analyzer.add_symbol_use(dot_expr.rhs.ast_node, symbol);

                if (concrete_proto->is_specialization()) {
                    out_call_expr.callee = specialize(symbol, concrete_proto->generic_args, out_call_expr.ast_node);
                } else {
                    out_call_expr.callee = analyzer.create<sir::SymbolExpr>({
                        .ast_node = out_call_expr.ast_node,
                        .type = symbol.get_type(),
                        .symbol = symbol,
                    });
                }

                out_call_expr.args = prepend_arg(base, out_call_expr.args);
                return Result::SUCCESS;
            }
        } else if (auto generic_param = base_type.match_symbol<sir::GenericParam>()) {
            std::string_view name = dot_expr.rhs.value;

            if (auto method = resolve_generic_method_call(*generic_param, name)) {
                analyzer.add_symbol_use(dot_expr.rhs.ast_node, method->symbol);

                if (!utils::is_one_of(
                        method->proto_def->role,
                        {sir::ProtoDef::Role::NONE, sir::ProtoDef::Role::COPY}
                    )) {
                    analyzer.report_generator.report_err_cannot_call_generic_operator_overload(dot_expr.rhs);
                    return Result::ERROR;
                }

                out_call_expr.callee = analyzer.create<sir::PlaceholderExpr>({
                    .ast_node = nullptr,
                    .type = method->type,
                    .kind = sir::PlaceholderExpr::GenericMethod{
                        .param = generic_param,
                        .proto_def = method->proto_def,
                        .symbol_name = method->symbol.get_name(),
                    },
                });

                out_call_expr.args = prepend_arg(base, out_call_expr.args);
                return Result::SUCCESS;
            }
        } else if (base_type.is_pseudo_type(sir::PseudoTypeKind::SELF_TYPE)) {
            sir::Symbol parent = analyzer.get_decl().get_parent();

            if (auto proto_def = parent.match<sir::ProtoDef>()) {
                sir::SymbolTable &symbol_table = *proto_def->block.symbol_table;

                if (auto symbol = symbol_table.look_up_local(dot_expr.rhs.value)) {
                    if (is_method(symbol)) {
                        method = ResolvedMethod{.symbol = symbol};
                    }
                }
            }
        } else if (auto pointer_type = base_type.match<sir::PointerType>()) {
            if (!pointer_type->base_type.match_concrete<sir::ProtoDef>()) {
                base = analyzer.builder.create_deref_expr(base, *pointer_type);
                base_type = pointer_type->base_type;
                continue;
            }
        } else if (auto reference_type = base_type.match<sir::ReferenceType>()) {
            base = analyzer.builder.create_deref_expr(base, *reference_type);
            base_type = reference_type->base_type;
            continue;
        } else {
            analyzer.report_generator.report_err_no_members(dot_expr);
            return Result::ERROR;
        }

        if (method) {
            break;
        }

        if (auto concrete_struct = base_type.match_concrete<sir::StructDef>()) {
            sir::SymbolTable &symbol_table = *concrete_struct->def->block.symbol_table;

            if (auto func_def = symbol_table.look_up_local(sir::MagicMethods::OP_DEREF)) {
                sir::Concrete<sir::FuncDef> func{&func_def.as<sir::FuncDef>(), concrete_struct->generic_args};
                base = analyzer.builder.create_method_call(base, func, dot_expr.ast_node);
                base_type = base.get_type();
                continue;
            }
        }

        analyzer.report_generator.report_err_no_method(dot_expr.rhs, base_type);
        return Result::ERROR;
    }

    // We used to specialize here using the generic arguments of the left-hand
    // side, but this crashes when the method itself is generic because in that
    // case not all arguments are known. Instead, we now leave the symbol
    // expression as-is and let the `self` type be inferred by generic argument
    // inference.

    out_call_expr.callee = analyzer.create<sir::SymbolExpr>({
        .ast_node = dot_expr.rhs.ast_node,
        .type = method->symbol.get_type(),
        .symbol = method->symbol,
    });

    out_call_expr.args = prepend_arg(base, out_call_expr.args);
    analyzer.add_symbol_use(dot_expr.rhs.ast_node, method->symbol);

    return Result::SUCCESS;
}

std::optional<ExprAnalyzer::ResolvedMethod> ExprAnalyzer::resolve_struct_method(
    sir::Concrete<sir::StructDef> struct_,
    std::string_view name
) {
    sir::SymbolTable &symbol_table = *struct_.def->block.symbol_table;

    if (auto symbol = symbol_table.look_up_local(name)) {
        if (is_method(symbol)) {
            return ResolvedMethod{.symbol = symbol};
        }
    }

    return {};
}

std::optional<ExprAnalyzer::ResolvedMethod> ExprAnalyzer::resolve_union_method(
    sir::Concrete<sir::UnionDef> union_,
    std::string_view name
) {
    sir::SymbolTable &symbol_table = *union_.def->block.symbol_table;

    if (auto symbol = symbol_table.look_up_local(name)) {
        if (is_method(symbol)) {
            return ResolvedMethod{.symbol = symbol};
        }
    }

    return {};
}

Result ExprAnalyzer::finalize_call_expr_args(
    sir::CallExpr &call_expr,
    sir::FuncType &func_type,
    sir::FuncDef *func_def
) {
    if (call_expr.args.size() != func_type.params.size()) {
        analyzer.report_generator.report_err_unexpected_arg_count(call_expr, func_type.params.size(), func_def);
        return Result::ERROR;
    }

    sir::FuncType *proto_method_type = nullptr;
    sir::Expr proto_self_type = nullptr;

    if (auto placeholder_expr = call_expr.callee.match<sir::PlaceholderExpr>()) {
        if (auto generic_method = std::get_if<sir::PlaceholderExpr::GenericMethod>(&placeholder_expr->kind)) {
            if (std::optional<unsigned> index = generic_method->proto_def->find_method(generic_method->symbol_name)) {
                sir::ProtoFuncDecl &decl = generic_method->proto_def->func_decls[*index];
                proto_method_type = &decl.get_type();
            }
        }
    }

    if (proto_method_type && !proto_method_type->params.empty()) {
        proto_self_type = proto_method_type->params[0].type;
    }

    for (unsigned i = 0; i < call_expr.args.size(); i++) {
        sir::Expr &arg = call_expr.args[i];
        sir::Expr expected_type = func_type.params[i].type;

        if (i == 0 && proto_self_type) {
            if (auto reference_type = proto_self_type.match<sir::ReferenceType>()) {
                expected_type = analyzer.builder.create_reference_type(arg.get_type(), reference_type->mut);
            } else {
                expected_type = arg.get_type();
            }
        }

        RESULT_PROPAGATE(ExprFinalizer{analyzer}.finalize_by_coercion(arg, expected_type));
    }

    return Result::SUCCESS;
}

void ExprAnalyzer::resolve_type_aliases(sir::Expr &expr) {
    while (auto type_alias = expr.match_concrete<sir::TypeAlias>()) {
        if (type_alias->generic_args.size() != type_alias->def->generic_params.size()) {
            // Surprisingly, we don't need to report an error here.
            // If all arguments are missing, the error will be reported in `analyze_type`.
            // If the number of arguments is wrong, the error will be reported in `analyze_bracket_expr`.
            return;
        }

        if (type_alias->def->is_generic()) {
            sir::Specializer specializer{analyzer.mod->trivial_arena, *type_alias};
            expr = specializer.specialize_expr(type_alias->def->type);
        } else {
            expr = type_alias->def->type;
        }
    }
}

sir::SpecializeExpr *ExprAnalyzer::specialize(
    sir::Symbol symbol,
    std::span<sir::Expr> generic_args,
    ASTNode *ast_node
) {
    std::span<sir::GenericParam *> generic_params = symbol.get_generic_params();
    sir::Specializer specializer{analyzer.mod->trivial_arena, generic_params, generic_args};

    sir::Expr type = nullptr;

    if (auto func_def = symbol.match<sir::FuncDef>()) {
        type = specializer.specialize_func_type(func_def->type);
    } else if (auto func_decl = symbol.match<sir::FuncDecl>()) {
        type = specializer.specialize_func_type(func_decl->type);
    }

    return analyzer.create(
        sir::SpecializeExpr{
            .ast_node = ast_node,
            .type = type,
            .symbol = symbol,
            .args = generic_args,
        }
    );
}

sir::Expr ExprAnalyzer::create_isize_cast(sir::Expr value) {
    // TODO: Add isize primitive type
    sir::Primitive target_type = analyzer.target->get_descr().is_wasm() ? sir::Primitive::I32 : sir::Primitive::I64;

    return analyzer.create(
        sir::CastExpr{
            .ast_node = value.get_ast_node(),
            .type = analyzer.create(
                sir::PrimitiveType{
                    .ast_node = nullptr,
                    .primitive = target_type,
                }
            ),
            .value = value,
        }
    );
}

std::span<sir::Expr> ExprAnalyzer::prepend_arg(sir::Expr arg, std::span<sir::Expr> args) {
    std::span<sir::Expr> result = analyzer.allocate_array<sir::Expr>(args.size() + 1);
    result[0] = arg;

    for (unsigned i = 0; i < args.size(); i++) {
        result[i + 1] = args[i];
    }

    return result;
}

sir::ProtoDef *ExprAnalyzer::proto_of(sir::BinaryOp op) {
    switch (op) {
        case sir::BinaryOp::ADD: return analyzer.std_add_def;
        case sir::BinaryOp::SUB: return analyzer.std_sub_def;
        case sir::BinaryOp::MUL: return analyzer.std_mul_def;
        case sir::BinaryOp::DIV: return analyzer.std_div_def;
        case sir::BinaryOp::MOD: return analyzer.std_mod_def;
        case sir::BinaryOp::BIT_AND: return analyzer.std_bit_and_def;
        case sir::BinaryOp::BIT_OR: return analyzer.std_bit_or_def;
        case sir::BinaryOp::BIT_XOR: return analyzer.std_bit_xor_def;
        case sir::BinaryOp::SHL: return analyzer.std_shl_def;
        case sir::BinaryOp::SHR: return analyzer.std_shr_def;
        case sir::BinaryOp::EQ: return analyzer.std_compare_def;
        case sir::BinaryOp::NE: return analyzer.std_compare_def;
        case sir::BinaryOp::GT: return analyzer.std_order_def;
        case sir::BinaryOp::LT: return analyzer.std_order_def;
        case sir::BinaryOp::GE: return analyzer.std_order_def;
        case sir::BinaryOp::LE: return analyzer.std_order_def;
        case sir::BinaryOp::AND: return nullptr;
        case sir::BinaryOp::OR: return nullptr;
    }
}

sir::Expr ExprAnalyzer::create_builtin(sir::Builtin builtin, sir::CallExpr &call_expr) {
    return analyzer.create<sir::BuiltinExpr>({
        .ast_node = call_expr.ast_node,
        .type = call_expr.type,
        .builtin = builtin,
        .args = call_expr.args,
    });
}

sir::ProtoDef *ExprAnalyzer::proto_of(sir::UnaryOp op) {
    switch (op) {
        case sir::UnaryOp::NEG: return analyzer.std_neg_def;
        case sir::UnaryOp::BIT_NOT: return analyzer.std_bit_not_def;
        case sir::UnaryOp::ADDR: return nullptr;
        case sir::UnaryOp::DEREF: return nullptr;
        case sir::UnaryOp::NOT: return nullptr;
        case sir::UnaryOp::REF: return nullptr;
        case sir::UnaryOp::REF_MUT: return nullptr;
        case sir::UnaryOp::SHARE: return nullptr;
    }
}

ExprAnalyzer::OperatorImpl ExprAnalyzer::binary_op_impl(sir::BinaryOp op, sir::Expr type) {
    if (auto primitive_type = type.match<sir::PrimitiveType>()) {
        bool supported = primitive_supports(primitive_type->primitive, op);
        return supported ? OperatorImpl::BUILTIN : OperatorImpl::NONE;
    } else if (auto pseudo_type = type.match<sir::PseudoType>()) {
        return pseudo_type_impl(pseudo_type->kind, op);
    } else if (type.match_concrete<sir::StructDef>()) {
        return OperatorImpl::OVERLOAD;
    } else if (type.is_symbol<sir::EnumDef>()) {
        switch (op) {
            case sir::BinaryOp::EQ:
            case sir::BinaryOp::NE: return OperatorImpl::BUILTIN;
            default: return OperatorImpl::NONE;
        }
    } else if (type.is<sir::PointerType>()) {
        switch (op) {
            case sir::BinaryOp::EQ:
            case sir::BinaryOp::NE:
            case sir::BinaryOp::ADD:
            case sir::BinaryOp::SUB: return OperatorImpl::BUILTIN;
            default: return OperatorImpl::NONE;
        }
    } else if (!type) {
        return OperatorImpl::BUILTIN;
    } else {
        return OperatorImpl::NONE;
    }
}

ExprAnalyzer::OperatorImpl ExprAnalyzer::unary_op_impl(sir::UnaryOp op, sir::Expr type) {
    switch (op) {
        case sir::UnaryOp::ADDR:
        case sir::UnaryOp::NOT:
        case sir::UnaryOp::REF:
        case sir::UnaryOp::REF_MUT:
        case sir::UnaryOp::SHARE: return OperatorImpl::BUILTIN;
        default: break;
    }

    if (auto primitive_type = type.match<sir::PrimitiveType>()) {
        bool supported = primitive_supports(primitive_type->primitive, op);
        return supported ? OperatorImpl::BUILTIN : OperatorImpl::NONE;
    } else if (auto pseudo_type = type.match<sir::PseudoType>()) {
        return pseudo_type_impl(pseudo_type->kind, op);
    } else if (type.match_concrete<sir::StructDef>()) {
        return OperatorImpl::OVERLOAD;
    } else if (auto pointer_type = type.match<sir::PointerType>()) {
        if (op == sir::UnaryOp::DEREF && !pointer_type->base_type.is_symbol<sir::ProtoDef>()) {
            return OperatorImpl::BUILTIN;
        } else {
            return OperatorImpl::NONE;
        }
    } else {
        return OperatorImpl::NONE;
    }
}

bool ExprAnalyzer::primitive_supports(sir::Primitive primitive, sir::BinaryOp op) {
    if (primitive == sir::Primitive::ADDR) {
        switch (op) {
            case sir::BinaryOp::EQ:
            case sir::BinaryOp::NE:
            case sir::BinaryOp::ADD:
            case sir::BinaryOp::SUB: return true;
            default: return false;
        }
    }

    if (op == sir::BinaryOp::EQ || op == sir::BinaryOp::NE) {
        if (primitive == sir::Primitive::VOID) {
            return false;
        }

        return true;
    } else if (utils::is_one_of(op, NUMERIC_OPS)) {
        switch (primitive) {
            case sir::Primitive::I8:
            case sir::Primitive::I16:
            case sir::Primitive::I32:
            case sir::Primitive::I64:
            case sir::Primitive::U8:
            case sir::Primitive::U16:
            case sir::Primitive::U32:
            case sir::Primitive::U64:
            case sir::Primitive::USIZE:
            case sir::Primitive::F32:
            case sir::Primitive::F64: return true;
            default: return false;
        }
    } else if (utils::is_one_of(op, INTEGER_OPS)) {
        switch (primitive) {
            case sir::Primitive::I8:
            case sir::Primitive::I16:
            case sir::Primitive::I32:
            case sir::Primitive::I64:
            case sir::Primitive::U8:
            case sir::Primitive::U16:
            case sir::Primitive::U32:
            case sir::Primitive::U64:
            case sir::Primitive::USIZE: return true;
            default: return false;
        }
    } else if (utils::is_one_of(op, LOGICAL_OPS)) {
        return primitive == sir::Primitive::BOOL;
    } else {
        return false;
    }
}

bool ExprAnalyzer::primitive_supports(sir::Primitive primitive, sir::UnaryOp op) {
    if (op == sir::UnaryOp::NEG) {
        switch (primitive) {
            case sir::Primitive::I8:
            case sir::Primitive::I16:
            case sir::Primitive::I32:
            case sir::Primitive::I64:
            case sir::Primitive::F32:
            case sir::Primitive::F64: return true;
            default: return false;
        }
    } else if (op == sir::UnaryOp::BIT_NOT) {
        switch (primitive) {
            case sir::Primitive::I8:
            case sir::Primitive::I16:
            case sir::Primitive::I32:
            case sir::Primitive::I64:
            case sir::Primitive::U8:
            case sir::Primitive::U16:
            case sir::Primitive::U32:
            case sir::Primitive::U64:
            case sir::Primitive::USIZE: return true;
            default: return false;
        }
    } else if (op == sir::UnaryOp::NOT) {
        return primitive == sir::Primitive::BOOL;
    } else {
        return false;
    }
}

ExprAnalyzer::OperatorImpl ExprAnalyzer::pseudo_type_impl(sir::PseudoTypeKind kind, sir::BinaryOp op) {
    switch (kind) {
        case sir::PseudoTypeKind::NONE_LITERAL:
        case sir::PseudoTypeKind::UNDEFINED_LITERAL: return OperatorImpl::NONE;
        case sir::PseudoTypeKind::STRING_LITERAL:
        case sir::PseudoTypeKind::ARRAY_LITERAL:
        case sir::PseudoTypeKind::MAP_LITERAL:
        case sir::PseudoTypeKind::SELF_TYPE: return OperatorImpl::OVERLOAD;
        default: break;
    }

    if (op == sir::BinaryOp::EQ || op == sir::BinaryOp::NE) {
        return OperatorImpl::BUILTIN;
    } else if (utils::is_one_of(op, NUMERIC_OPS)) {
        switch (kind) {
            case sir::PseudoTypeKind::INT_LITERAL:
            case sir::PseudoTypeKind::FP_LITERAL: return OperatorImpl::BUILTIN;
            case sir::PseudoTypeKind::NULL_LITERAL:
                return op == sir::BinaryOp::ADD ? OperatorImpl::BUILTIN : OperatorImpl::NONE;
            default: return OperatorImpl::NONE;
        }
    } else if (utils::is_one_of(op, INTEGER_OPS)) {
        return kind == sir::PseudoTypeKind::INT_LITERAL ? OperatorImpl::BUILTIN : OperatorImpl::NONE;
    } else {
        return OperatorImpl::NONE;
    }
}

ExprAnalyzer::OperatorImpl ExprAnalyzer::pseudo_type_impl(sir::PseudoTypeKind kind, sir::UnaryOp op) {
    switch (kind) {
        case sir::PseudoTypeKind::NONE_LITERAL:
        case sir::PseudoTypeKind::UNDEFINED_LITERAL: return OperatorImpl::NONE;
        case sir::PseudoTypeKind::STRING_LITERAL:
        case sir::PseudoTypeKind::ARRAY_LITERAL:
        case sir::PseudoTypeKind::MAP_LITERAL:
        case sir::PseudoTypeKind::SELF_TYPE: return OperatorImpl::OVERLOAD;
        default: break;
    }

    if (op == sir::UnaryOp::NEG) {
        if (kind == sir::PseudoTypeKind::INT_LITERAL || kind == sir::PseudoTypeKind::FP_LITERAL) {
            return OperatorImpl::BUILTIN;
        } else {
            return OperatorImpl::NONE;
        }
    } else {
        return OperatorImpl::NONE;
    }
}

bool ExprAnalyzer::can_be_coerced(sir::Expr value) {
    if (auto dot_expr = value.match<sir::DotExpr>()) {
        return !dot_expr->lhs;
    }

    return analyzer.get_resolved_type(value).is<sir::PseudoType>();
}

bool ExprAnalyzer::is_non_generic(sir::Expr type) {
    // TODO: Generalize.
    if (type.is<sir::PrimitiveType>()) {
        return true;
    } else if (auto symbol_expr = type.match<sir::SymbolExpr>()) {
        return !symbol_expr->symbol.is<sir::GenericParam>() && !symbol_expr->symbol.is<sir::TypeAlias>();
    } else if (auto specialize_expr = type.match<sir::SpecializeExpr>()) {
        if (specialize_expr->symbol.is<sir::GenericParam>()) {
            return false;
        }

        for (sir::Expr generic_arg : specialize_expr->args) {
            if (!is_non_generic(generic_arg)) {
                return false;
            }
        }

        return true;
    } else {
        return false;
    }
}

bool ExprAnalyzer::is_method(sir::Symbol symbol) {
    if (auto func_def = symbol.match<sir::FuncDef>()) {
        return func_def->is_method();
    } else if (auto func_decl = symbol.match<sir::FuncDecl>()) {
        return func_decl->is_method();
    } else if (auto overload_set = symbol.match<sir::OverloadSet>()) {
        for (sir::FuncDef *func_def : overload_set->func_defs) {
            if (func_def->is_method()) {
                return true;
            }
        }

        return false;
    } else if (symbol.is<sir::DefaultMethod>()) {
        return true;
    } else {
        return false;
    }
}

} // namespace banjo::sema
