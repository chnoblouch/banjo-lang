#include "expr_finalizer.hpp"

#include "banjo/sema/completion_context.hpp"
#include "banjo/sema/expr_property_analyzer.hpp"
#include "banjo/sema/result_macros.hpp"
#include "banjo/sema/semantic_analyzer.hpp"
#include "banjo/sir/sir.hpp"
#include "banjo/sir/sir_create.hpp"
#include "banjo/sir/specializer.hpp"
#include "banjo/sir/type_constraints.hpp"
#include "banjo/utils/macros.hpp"

#include <array>
#include <cstdint>
#include <limits>
#include <span>
#include <unordered_map>

namespace banjo::sema {

ExprFinalizer::ExprFinalizer(SemanticAnalyzer &analyzer) : analyzer(analyzer) {}

Result ExprFinalizer::finalize_by_coercion(sir::Expr &expr, sir::Expr expected_type) {
    if (auto undefined_literal = expr.match<sir::UndefinedLiteral>()) {
        undefined_literal->type = expected_type;
        return Result::SUCCESS;
    }

    if (auto dot_expr = expr.match<sir::DotExpr>()) {
        if (!dot_expr->lhs) {
            return infer_dot_expr_lhs(*dot_expr, expected_type, expr);
        }
    }

    sir::Expr type = analyzer.get_resolved_type(expr);

    if (expected_type.is_primitive_type(sir::Primitive::ADDR) && type.is_addr_like_type()) {
        expr = analyzer.create<sir::CoercionExpr>({
            .ast_node = expr.get_ast_node(),
            .type = expected_type,
            .value = expr,
        });

        return Result::SUCCESS;
    }

    if (type != expected_type) {
        if (type.is<sir::NeverType>()) {
            return coerce_never(expr, expected_type);
        } else if (auto reference_type = expected_type.match<sir::ReferenceType>()) {
            return coerce_to_reference(expr, *reference_type);
        } else if (expected_type.is_symbol<sir::UnionDef>()) {
            return coerce_to_union(expr, expected_type);
        } else if (auto concrete_proto = expected_type.match_proto_ptr()) {
            return coerce_to_proto_ptr(expr, *concrete_proto, expected_type);
        } else if (auto concrete_struct = expected_type.match_concrete<sir::StructDef>()) {
            if (concrete_struct->def == analyzer.std_optional_def) {
                return coerce_to_std_optional(expr, *concrete_struct);
            } else if (concrete_struct->def == analyzer.std_result_def) {
                return coerce_to_std_result(expr, *concrete_struct);
            }
        }
    }

    if (auto array_literal = expr.match<sir::ArrayLiteral>()) {
        return finalize_coercion(*array_literal, expected_type, expr);
    } else if (auto struct_literal = expr.match<sir::StructLiteral>()) {
        return finalize_coercion(*struct_literal, expected_type);
    } else if (auto map_literal = expr.match<sir::MapLiteral>()) {
        return finalize_coercion(*map_literal, expected_type, expr);
    } else if (auto tuple_literal = expr.match<sir::TupleExpr>()) {
        return finalize_coercion(*tuple_literal, expected_type);
    }

    if (type == expected_type) {
        return Result::SUCCESS;
    }

    if (auto int_literal = expr.match<sir::IntLiteral>()) {
        return finalize_coercion(*int_literal, expected_type);
    } else if (auto fp_literal = expr.match<sir::FPLiteral>()) {
        return finalize_coercion(*fp_literal, expected_type);
    } else if (auto char_literal = expr.match<sir::CharLiteral>()) {
        return finalize_coercion(*char_literal, expected_type);
    } else if (auto null_literal = expr.match<sir::NullLiteral>()) {
        return finalize_coercion(*null_literal, expected_type);
    } else if (auto none_literal = expr.match<sir::NoneLiteral>()) {
        analyzer.report_generator.report_err_cannot_coerce(*none_literal, expected_type);
        return Result::ERROR;
    } else if (auto string_literal = expr.match<sir::StringLiteral>()) {
        return finalize_coercion(*string_literal, expected_type, expr);
    } else if (auto binary_expr = expr.match<sir::BinaryExpr>()) {
        return finalize_coercion(*binary_expr, expected_type);
    } else if (auto unary_expr = expr.match<sir::UnaryExpr>()) {
        return finalize_coercion(*unary_expr, expected_type);
    } else {
        if (type) {
            analyzer.report_generator.report_err_type_mismatch(expr, expected_type, type);
        }

        return Result::ERROR;
    }
}

Result ExprFinalizer::infer_dot_expr_lhs(sir::DotExpr &dot_expr, sir::Expr type, sir::Expr &out_expr) {
    if (analyzer.mode == Mode::COMPLETION && dot_expr.rhs.is_completion_token()) {
        analyzer.completion_context = CompleteAfterImplicitDot{.type = type};
        return Result::SUCCESS;
    }

    if (!type.is_symbol<sir::EnumDef>()) {
        analyzer.report_generator.report_err_cannot_infer_lhs(dot_expr, type);
        return Result::ERROR;
    }

    sir::DeclBlock *decl_block = type.as<sir::SymbolExpr>().symbol.get_decl_block();
    SymbolLookupResult lookup_result = analyzer.symbol_ctx.look_up_rhs_local(dot_expr, *decl_block->symbol_table);

    if (!lookup_result.symbol) {
        out_expr = sir::create_error_value(analyzer.get_mod(), dot_expr.ast_node);
        analyzer.report_generator.report_err_symbol_not_found(dot_expr.rhs);
        return Result::ERROR;
    }

    analyzer.add_symbol_use(dot_expr.rhs.ast_node, lookup_result.symbol);

    out_expr = analyzer.create<sir::SymbolExpr>({
        .ast_node = dot_expr.ast_node,
        .type = lookup_result.symbol.get_type(),
        .symbol = lookup_result.symbol,
    });

    return Result::SUCCESS;
}

Result ExprFinalizer::coerce_never(sir::Expr &inout_expr, sir::Expr type) {
    inout_expr = analyzer.create<sir::CoercionExpr>({
        .ast_node = inout_expr.get_ast_node(),
        .type = type,
        .value = inout_expr,
    });

    return Result::SUCCESS;
}

Result ExprFinalizer::coerce_to_reference(sir::Expr &inout_expr, sir::ReferenceType &reference_type) {
    Result partial_result;

    if (analyzer.get_resolved_type(inout_expr).match_proto_ptr()) {
        partial_result = ExprFinalizer(analyzer).finalize(inout_expr);
        if (partial_result != Result::SUCCESS) {
            return Result::ERROR;
        }

        inout_expr = analyzer.create<sir::CoercionExpr>({
            .ast_node = inout_expr.get_ast_node(),
            .type = &reference_type,
            .value = inout_expr,
        });

        return Result::SUCCESS;
    }

    partial_result = ExprFinalizer(analyzer).finalize_by_coercion(inout_expr, reference_type.base_type);
    if (partial_result != Result::SUCCESS) {
        return Result::ERROR;
    }

    sir::Expr base_expr = inout_expr;

    inout_expr = analyzer.create<sir::UnaryExpr>({
        .ast_node = inout_expr.get_ast_node(),
        .type = &reference_type,
        .op = sir::UnaryOp::ADDR,
        .value = inout_expr,
    });

    if (reference_type.mut) {
        ExprProperties props = ExprPropertyAnalyzer().analyze(base_expr);

        if (props.mutability == Mutability::IMMUTABLE_REF) {
            analyzer.report_generator.report_err_ref_immut_to_mut(base_expr, props.base_value);
            return Result::ERROR;
        }
    }

    return Result::SUCCESS;
}

Result ExprFinalizer::coerce_to_union(sir::Expr &inout_expr, sir::Expr union_type) {
    Result partial_result;

    partial_result = ExprFinalizer(analyzer).finalize(inout_expr);
    if (partial_result != Result::SUCCESS) {
        return Result::ERROR;
    }

    // FIXME: Handle the case where coercion is not possible.

    inout_expr = analyzer.create(
        sir::CoercionExpr{
            .ast_node = nullptr,
            .type = union_type,
            .value = inout_expr,
        }
    );

    return Result::SUCCESS;
}

Result ExprFinalizer::coerce_to_proto_ptr(
    sir::Expr &inout_expr,
    sir::Concrete<sir::ProtoDef> concrete_proto,
    sir::Expr proto_ptr_type
) {
    RESULT_PROPAGATE(ExprFinalizer{analyzer}.finalize(inout_expr));

    sir::Expr type = analyzer.get_resolved_type(inout_expr);
    if (type == proto_ptr_type) {
        return Result::SUCCESS;
    }

    bool is_valid = false;

    if (auto pointer_type = type.match<sir::PointerType>()) {
        sir::Expr base_type = pointer_type->base_type;

        if (auto struct_def = base_type.match_symbol<sir::StructDef>()) {
            is_valid = struct_def->has_impl_for(concrete_proto);
        } else if (auto generic_param = base_type.match_symbol<sir::GenericParam>()) {
            is_valid = sir::implements(generic_param->constraint, concrete_proto);
        }
    }

    if (!is_valid) {
        analyzer.report_generator.report_err_cannot_coerce(inout_expr, proto_ptr_type);
        return Result::ERROR;
    }

    inout_expr = analyzer.create<sir::CoercionExpr>({
        .ast_node = nullptr,
        .type = proto_ptr_type,
        .value = inout_expr,
    });

    return Result::SUCCESS;
}

Result ExprFinalizer::coerce_to_std_optional(sir::Expr &inout_expr, sir::Concrete<sir::StructDef> specialization) {
    Result partial_result;

    if (inout_expr.is<sir::NoneLiteral>()) {
        create_std_optional_none(specialization, inout_expr);
        return Result::SUCCESS;
    }

    partial_result = ExprFinalizer(analyzer).finalize_by_coercion(inout_expr, specialization.generic_args[0]);
    if (partial_result != Result::SUCCESS) {
        return partial_result;
    }

    create_std_optional_some(specialization, inout_expr);
    return Result::SUCCESS;
}

Result ExprFinalizer::coerce_to_std_result(sir::Expr &inout_expr, sir::Concrete<sir::StructDef> specialization) {
    Result partial_result;

    partial_result = ExprFinalizer(analyzer).finalize(inout_expr);
    if (partial_result != Result::SUCCESS) {
        return partial_result;
    }

    sir::Expr type = analyzer.get_resolved_type(inout_expr);

    if (type == specialization.generic_args[0]) {
        create_std_result_success(specialization, inout_expr);
        return Result::SUCCESS;
    } else if (type == specialization.generic_args[1]) {
        create_std_result_failure(specialization, inout_expr);
        return Result::SUCCESS;
    } else {
        analyzer.report_generator.report_err_cannot_coerce_result(inout_expr, specialization);
        return Result::ERROR;
    }
}

Result ExprFinalizer::finalize_coercion(sir::IntLiteral &int_literal, sir::Expr type) {
    if (!(type.is_int_type() || type.is_addr_like_type())) {
        analyzer.report_generator.report_err_cannot_coerce(int_literal, type);
        return Result::ERROR;
    }

    int_literal.type = type;
    check_int_literal_range(int_literal);

    return Result::SUCCESS;
}

Result ExprFinalizer::finalize_coercion(sir::FPLiteral &fp_literal, sir::Expr type) {
    if (!type.is_fp_type()) {
        analyzer.report_generator.report_err_cannot_coerce(fp_literal, type);
        return Result::ERROR;
    }

    fp_literal.type = type;
    return Result::SUCCESS;
}

Result ExprFinalizer::finalize_coercion(sir::CharLiteral &char_literal, sir::Expr type) {
    if (auto primitive_type = type.match<sir::PrimitiveType>()) {
        sir::Primitive primitive = primitive_type->primitive;

        if (primitive == sir::Primitive::CHAR) {
            char_literal.type = type;
            return Result::SUCCESS;
        } else if (primitive == sir::Primitive::U8) {
            if (char_literal.value < 0x80) {
                char_literal.type = type;
                return Result::SUCCESS;
            } else {
                analyzer.report_generator.report_err_cannot_coerce_multibyte(char_literal, type);
                return Result::ERROR;
            }
        }
    }

    analyzer.report_generator.report_err_cannot_coerce(char_literal, type);
    return Result::ERROR;
}

Result ExprFinalizer::finalize_coercion(sir::NullLiteral &null_literal, sir::Expr type) {
    if (!type.is_addr_like_type()) {
        analyzer.report_generator.report_err_cannot_coerce(null_literal, type);
        return Result::ERROR;
    }

    null_literal.type = type;
    return Result::SUCCESS;
}

Result ExprFinalizer::finalize_coercion(sir::ArrayLiteral &array_literal, sir::Expr type, sir::Expr &out_expr) {
    if (auto concrete_struct = type.match_specialization(*analyzer.std_array_def)) {
        sir::Expr element_type = concrete_struct->generic_args[0];

        array_literal.type = type;
        finalize_array_literal_elements(array_literal, element_type);
        create_std_array(array_literal, element_type, out_expr);
        return Result::SUCCESS;
    } else if (auto concrete_struct = type.match_specialization(*analyzer.std_slice_def)) {
        sir::Expr element_type = concrete_struct->generic_args[0];

        array_literal.type = type;
        finalize_array_literal_elements(array_literal, element_type);
        create_std_slice(array_literal, element_type, out_expr);
        return Result::SUCCESS;
    } else if (auto static_array_type = type.match<sir::StaticArrayType>()) {
        array_literal.type = type;
        finalize_array_literal_elements(array_literal, static_array_type->base_type);

        unsigned expected_length;

        if (auto int_literal = static_array_type->length.match<sir::IntLiteral>()) {
            if (int_literal->value >= 0) {
                expected_length = int_literal->value.to_u64();
            } else {
                return Result::ERROR;
            }
        } else {
            return Result::ERROR;
        }

        unsigned length = array_literal.values.size();

        if (length != expected_length) {
            analyzer.report_generator.report_err_unexpected_array_length(array_literal, expected_length);
            return Result::ERROR;
        }

        return Result::SUCCESS;
    } else {
        analyzer.report_generator.report_err_cannot_coerce(array_literal, type);
        return Result::ERROR;
    }
}

Result ExprFinalizer::finalize_coercion(sir::StringLiteral &string_literal, sir::Expr type, sir::Expr &out_expr) {
    if (type.is_u8_ptr()) {
        string_literal.type = type;
        return Result::SUCCESS;
    } else if (type.is_symbol(analyzer.std_string_def)) {
        create_std_string(string_literal, out_expr);
        return Result::SUCCESS;
    } else if (type.is_symbol(analyzer.std_string_slice_def)) {
        create_std_string_slice(string_literal, out_expr);
        return Result::SUCCESS;
    } else {
        analyzer.report_generator.report_err_cannot_coerce(string_literal, type);
        return Result::ERROR;
    }
}

Result ExprFinalizer::finalize_coercion(sir::StructLiteral &struct_literal, sir::Expr type) {
    if (!struct_literal.type) {
        if (type.is_symbol<sir::StructDef>()) {
            struct_literal.type = type;
        } else {
            analyzer.report_generator.report_err_cannot_coerce(struct_literal, type);
            return Result::ERROR;
        }
    }

    finalize_struct_literal_fields(struct_literal);

    if (struct_literal.type != type) {
        analyzer.report_generator.report_err_type_mismatch(&struct_literal, type, struct_literal.type);
        return Result::ERROR;
    }

    return Result::SUCCESS;
}

Result ExprFinalizer::finalize_coercion(sir::TupleExpr &tuple_literal, sir::Expr type) {
    Result partial_result;
    Result result = Result::SUCCESS;

    if (auto tuple_type = type.match<sir::TupleExpr>()) {
        if (tuple_literal.exprs.size() == tuple_type->exprs.size()) {
            for (unsigned i = 0; i < tuple_literal.exprs.size(); i++) {
                sir::Expr &value = tuple_literal.exprs[i];

                partial_result = ExprFinalizer(analyzer).finalize_by_coercion(value, tuple_type->exprs[i]);
                if (partial_result != Result::SUCCESS) {
                    result = Result::ERROR;
                }

                tuple_literal.type.as<sir::TupleExpr>().exprs[i] = analyzer.get_resolved_type(value);
            }

            if (result != Result::SUCCESS) {
                return Result::ERROR;
            }

            if (tuple_literal.type != type) {
                analyzer.report_generator.report_err_type_mismatch(&tuple_literal, type, tuple_literal.type);
                return Result::ERROR;
            }

            tuple_literal.type = type;
            return result;
        }
    }

    analyzer.report_generator.report_err_type_mismatch(&tuple_literal, type, tuple_literal.type);
    return Result::ERROR;
}

Result ExprFinalizer::finalize_coercion(sir::MapLiteral &map_literal, sir::Expr type, sir::Expr &out_expr) {
    if (auto concrete_struct = type.match_specialization(*analyzer.std_map_def)) {
        sir::Expr key_type = concrete_struct->generic_args[0];
        sir::Expr value_type = concrete_struct->generic_args[1];

        map_literal.type = type;
        finalize_map_literal_elements(map_literal, key_type, value_type);
        create_std_map(map_literal, out_expr);
        return Result::SUCCESS;
    } else {
        analyzer.report_generator.report_err_cannot_coerce(map_literal, type);
        return Result::ERROR;
    }
}

Result ExprFinalizer::finalize_coercion(sir::BinaryExpr &binary_expr, sir::Expr type) {
    if (binary_expr.is_numeric_op()) {
        Result result = Result::SUCCESS;

        if (binary_expr.type.is<sir::PseudoType>()) {
            RESULT_MERGE(result, ExprFinalizer{analyzer}.finalize_by_coercion(binary_expr.lhs, type));
            RESULT_MERGE(result, ExprFinalizer{analyzer}.finalize_by_coercion(binary_expr.rhs, type));
        }

        binary_expr.type = analyzer.get_resolved_type(binary_expr.lhs);
        RESULT_PROPAGATE(result);
    } else {
        // If the expression returns a boolean, the operands have already been
        // analyzed in the first phase of expression analysis.
        ASSERT(binary_expr.is_comparison_op() || binary_expr.is_logical_op());
        return Result::SUCCESS;
    }

    if (binary_expr.type != type) {
        analyzer.report_generator.report_err_type_mismatch(&binary_expr, type, binary_expr.type);
        return Result::ERROR;
    }

    return Result::SUCCESS;
}

Result ExprFinalizer::finalize_coercion(sir::UnaryExpr &unary_expr, sir::Expr type) {
    Result result = Result::SUCCESS;

    if (unary_expr.op == sir::UnaryOp::NEG || unary_expr.op == sir::UnaryOp::BIT_NOT) {
        RESULT_MERGE(result, ExprFinalizer{analyzer}.finalize_by_coercion(unary_expr.value, type));
    } else {
        RESULT_MERGE(result, ExprFinalizer{analyzer}.finalize(unary_expr.value));
    }

    // FIXME: What is going on.
    if (unary_expr.type.is<sir::PseudoType>() && !unary_expr.type.is_pseudo_type(sir::PseudoTypeKind::SELF_TYPE)) {
        unary_expr.type = analyzer.get_resolved_type(unary_expr.value);
    }

    RESULT_PROPAGATE(result);

    if (unary_expr.type != type) {
        analyzer.report_generator.report_err_type_mismatch(&unary_expr, type, unary_expr.type);
        return Result::ERROR;
    }

    return Result::SUCCESS;
}

Result ExprFinalizer::finalize(sir::Expr &expr) {
    if (auto int_literal = expr.match<sir::IntLiteral>()) return finalize_default(*int_literal);
    else if (auto fp_literal = expr.match<sir::FPLiteral>()) return finalize_default(*fp_literal);
    else if (auto char_literal = expr.match<sir::CharLiteral>()) return finalize_default(*char_literal);
    else if (auto null_literal = expr.match<sir::NullLiteral>()) return finalize_default(*null_literal);
    else if (auto none_literal = expr.match<sir::NoneLiteral>()) return finalize_default(*none_literal);
    else if (auto undefined_literal = expr.match<sir::UndefinedLiteral>()) return finalize_default(*undefined_literal);
    else if (auto array_literal = expr.match<sir::ArrayLiteral>()) return finalize_default(*array_literal, expr);
    else if (auto string_literal = expr.match<sir::StringLiteral>()) return finalize_default(*string_literal, expr);
    else if (auto struct_literal = expr.match<sir::StructLiteral>()) return finalize_default(*struct_literal);
    else if (auto tuple_literal = expr.match<sir::TupleExpr>()) return finalize_default(*tuple_literal);
    else if (auto binary_expr = expr.match<sir::BinaryExpr>()) return finalize_default(*binary_expr);
    else if (auto unary_expr = expr.match<sir::UnaryExpr>()) return finalize_default(*unary_expr);
    else if (auto map_literal = expr.match<sir::MapLiteral>()) return finalize_default(*map_literal, expr);
    else if (auto dot_expr = expr.match<sir::DotExpr>()) return finalize_default(*dot_expr);
    else return Result::SUCCESS;
}

Result ExprFinalizer::finalize_group(std::span<sir::Expr *> exprs, sir::Expr expected_type /* = nullptr */) {
    Result result = Result::SUCCESS;
    sir::Expr *analyzed_expr = nullptr;

    if (!expected_type) {
        for (sir::Expr *expr : exprs) {
            if (!is_type_fluid(*expr)) {
                RESULT_MERGE(result, finalize(*expr));

                analyzed_expr = expr;
                expected_type = expr->get_type();
                break;
            }
        }
    }

    if (!expected_type) {
        for (sir::Expr *expr : exprs) {
            if (expr->get_type().is<sir::PseudoType>()) {
                RESULT_MERGE(result, finalize(*expr));

                analyzed_expr = expr;
                expected_type = expr->get_type();
                break;
            }
        }
    }

    ASSERT(expected_type);

    for (sir::Expr *expr : exprs) {
        if (expr == analyzed_expr) {
            continue;
        }

        RESULT_MERGE(result, finalize_by_coercion(*expr, expected_type));
    }

    return result;
}

Result ExprFinalizer::finalize_default(sir::IntLiteral &int_literal) {
    int_literal.type = analyzer.create<sir::PrimitiveType>({
        .ast_node = nullptr,
        .primitive = sir::Primitive::I32,
    });

    check_int_literal_range(int_literal);
    return Result::SUCCESS;
}

Result ExprFinalizer::finalize_default(sir::FPLiteral &fp_literal) {
    fp_literal.type = analyzer.create<sir::PrimitiveType>({
        .ast_node = nullptr,
        .primitive = sir::Primitive::F32,
    });

    return Result::SUCCESS;
}

Result ExprFinalizer::finalize_default(sir::CharLiteral &char_literal) {
    char_literal.type = analyzer.create<sir::PrimitiveType>({
        .ast_node = nullptr,
        .primitive = sir::Primitive::CHAR,
    });

    return Result::SUCCESS;
}

Result ExprFinalizer::finalize_default(sir::NullLiteral &null_literal) {
    null_literal.type = analyzer.create<sir::PrimitiveType>({
        .ast_node = nullptr,
        .primitive = sir::Primitive::ADDR,
    });

    return Result::SUCCESS;
}

Result ExprFinalizer::finalize_default(sir::NoneLiteral &none_literal) {
    analyzer.report_generator.report_err_cannot_infer_type(none_literal);
    return Result::ERROR;
}

Result ExprFinalizer::finalize_default(sir::UndefinedLiteral &undefined_literal) {
    analyzer.report_generator.report_err_cannot_infer_type(undefined_literal);
    return Result::ERROR;
}

Result ExprFinalizer::finalize_default(sir::ArrayLiteral &array_literal, sir::Expr &out_expr) {
    if (array_literal.values.empty()) {
        analyzer.report_generator.report_err_cannot_infer_type(array_literal);
        return Result::ERROR;
    }

    finalize_array_literal_elements(array_literal, nullptr);
    create_std_array(array_literal, analyzer.get_resolved_type(array_literal.values[0]), out_expr);
    return Result::SUCCESS;
}

Result ExprFinalizer::finalize_default(sir::StringLiteral &string_literal, sir::Expr &out_expr) {
    create_std_string(string_literal, out_expr);
    return Result::SUCCESS;
}

Result ExprFinalizer::finalize_default(sir::StructLiteral &struct_literal) {
    if (!struct_literal.type) {
        analyzer.report_generator.report_err_cannot_infer_type(struct_literal);
        return Result::ERROR;
    }

    finalize_struct_literal_fields(struct_literal);
    return Result::SUCCESS;
}

Result ExprFinalizer::finalize_default(sir::TupleExpr &tuple_literal) {
    if (!tuple_literal.type) {
        return Result::SUCCESS;
    }

    sir::TupleExpr &tuple_type = tuple_literal.type.as<sir::TupleExpr>();

    for (unsigned i = 0; i < tuple_literal.exprs.size(); i++) {
        sir::Expr &value = tuple_literal.exprs[i];
        ExprFinalizer(analyzer).finalize(value);
        tuple_type.exprs[i] = analyzer.get_resolved_type(value);
    }

    return Result::SUCCESS;
}

Result ExprFinalizer::finalize_default(sir::MapLiteral &map_literal, sir::Expr &out_expr) {
    finalize_map_literal_elements(map_literal, nullptr, nullptr);
    create_std_map(map_literal, out_expr);
    return Result::SUCCESS;
}

Result ExprFinalizer::finalize_default(sir::BinaryExpr &binary_expr) {
    if (!binary_expr.type.is<sir::PseudoType>()) {
        return Result::SUCCESS;
    }

    Result lhs_result = ExprFinalizer(analyzer).finalize(binary_expr.lhs);
    Result rhs_result = ExprFinalizer(analyzer).finalize(binary_expr.rhs);

    if (lhs_result != Result::SUCCESS || rhs_result != Result::SUCCESS) {
        return Result::ERROR;
    }

    sir::Expr lhs_type = analyzer.get_resolved_type(binary_expr.lhs);
    sir::Expr rhs_type = analyzer.get_resolved_type(binary_expr.rhs);

    if (lhs_type == rhs_type) {
        binary_expr.type = lhs_type;
        return Result::SUCCESS;
    } else {
        analyzer.report_generator.report_err_type_mismatch(binary_expr.rhs, lhs_type, rhs_type);
        return Result::ERROR;
    }
}

Result ExprFinalizer::finalize_default(sir::UnaryExpr &unary_expr) {
    ExprFinalizer(analyzer).finalize(unary_expr.value);

    // FIXME
    if (unary_expr.type.is<sir::PseudoType>() && !unary_expr.type.is_pseudo_type(sir::PseudoTypeKind::SELF_TYPE)) {
        unary_expr.type = analyzer.get_resolved_type(unary_expr.type);
    }

    return Result::SUCCESS;
}

Result ExprFinalizer::finalize_default(sir::DotExpr &dot_expr) {
    if (!dot_expr.lhs) {
        analyzer.report_generator.report_err_cannot_infer_lhs(dot_expr);
        return Result::ERROR;
    }

    return Result::SUCCESS;
}

void ExprFinalizer::create_std_string(sir::StringLiteral &string_literal, sir::Expr &out_expr) {
    sir::StructDef &struct_def = *analyzer.std_string_def;
    sir::FuncDef &func_def = struct_def.block.symbol_table->look_up_local("__internal_make").as<sir::FuncDef>();

    sir::Expr callee = analyzer.create<sir::SymbolExpr>({
        .ast_node = nullptr,
        .type = &func_def.type,
        .symbol = &func_def,
    });

    sir::Expr data_pointer = analyzer.create<sir::StringLiteral>({
        .ast_node = string_literal.ast_node,
        .type = func_def.type.params[0].type,
        .value = analyzer.create_string(string_literal.value),
    });

    sir::Expr length = analyzer.create<sir::IntLiteral>({
        .ast_node = nullptr,
        .type = sir::create_primitive_type(analyzer.get_mod(), sir::Primitive::USIZE),
        .value = static_cast<unsigned>(string_literal.value.size()),
    });

    out_expr = analyzer.create<sir::CallExpr>({
        .ast_node = nullptr,
        .type = func_def.type.return_type,
        .callee = callee,
        .args = analyzer.create_array({data_pointer, length}),
    });
}

void ExprFinalizer::create_std_string_slice(sir::StringLiteral &string_literal, sir::Expr &out_expr) {
    sir::StructDef &struct_def = *analyzer.std_string_slice_def;
    sir::FuncDef &func_def = struct_def.block.symbol_table->look_up_local("__internal_make").as<sir::FuncDef>();

    sir::Expr callee = analyzer.create<sir::SymbolExpr>({
        .ast_node = nullptr,
        .type = &func_def.type,
        .symbol = &func_def,
    });

    sir::Expr data_pointer = analyzer.create<sir::StringLiteral>({
        .ast_node = string_literal.ast_node,
        .type = func_def.type.params[0].type,
        .value = analyzer.create_string(string_literal.value),
    });

    sir::Expr length = analyzer.create<sir::IntLiteral>({
        .ast_node = nullptr,
        .type = sir::create_primitive_type(analyzer.get_mod(), sir::Primitive::USIZE),
        .value = static_cast<unsigned>(string_literal.value.size()),
    });

    out_expr = analyzer.create<sir::CallExpr>({
        .ast_node = nullptr,
        .type = func_def.type.return_type,
        .callee = callee,
        .args = analyzer.create_array({data_pointer, length}),
    });
}

void ExprFinalizer::create_std_array(
    sir::ArrayLiteral &array_literal,
    const sir::Expr &element_type,
    sir::Expr &out_expr
) {
    array_literal.type = analyzer.create<sir::StaticArrayType>({
        .ast_node = nullptr,
        .base_type = element_type,
        .length = analyzer.create<sir::IntLiteral>({
            .ast_node = nullptr,
            .type = nullptr,
            .value = static_cast<unsigned>(array_literal.values.size()),
        }),
    });

    sir::Expr array_pointer = sir::create_unary_ref(analyzer.get_mod(), &array_literal);

    sir::Expr data_pointer = analyzer.create<sir::CastExpr>({
        .ast_node = nullptr,
        .type = analyzer.create<sir::PointerType>({
            .ast_node = nullptr,
            .base_type = element_type,
        }),
        .value = array_pointer,
    });

    sir::Expr length = analyzer.create<sir::IntLiteral>({
        .ast_node = nullptr,
        .type = sir::create_primitive_type(analyzer.get_mod(), sir::Primitive::USIZE),
        .value = static_cast<unsigned>(array_literal.values.size()),
    });

    sir::StructDef &array_type = *analyzer.std_array_def;

    sir::Concrete<sir::FuncDef> concrete_func{
        .def = &array_type.block.symbol_table->look_up_local("__internal_make").as<sir::FuncDef>(),
        .generic_args = analyzer.create_array({element_type}),
    };

    std::span<sir::Expr> call_args = analyzer.create_array({data_pointer, length});
    out_expr = sir::create_call(analyzer.get_mod(), concrete_func, call_args);
}

void ExprFinalizer::create_std_slice(
    sir::ArrayLiteral &array_literal,
    const sir::Expr &element_type,
    sir::Expr &out_expr
) {
    array_literal.type = analyzer.create(
        sir::StaticArrayType{
            .ast_node = nullptr,
            .base_type = element_type,
            .length = analyzer.create(
                sir::IntLiteral{
                    .ast_node = nullptr,
                    .type = nullptr,
                    .value = static_cast<unsigned>(array_literal.values.size()),
                }
            ),
        }
    );

    sir::Expr array_pointer = sir::create_unary_ref(analyzer.get_mod(), &array_literal);

    sir::Expr data_pointer = analyzer.create(
        sir::CastExpr{
            .ast_node = nullptr,
            .type = analyzer.create(
                sir::PointerType{
                    .ast_node = nullptr,
                    .base_type = element_type,
                }
            ),
            .value = array_pointer,
        }
    );

    sir::Expr length = analyzer.create(
        sir::IntLiteral{
            .ast_node = nullptr,
            .type = sir::create_primitive_type(analyzer.get_mod(), sir::Primitive::USIZE),
            .value = static_cast<unsigned>(array_literal.values.size()),
        }
    );

    sir::StructDef &slice_type = *analyzer.std_slice_def;

    sir::Concrete<sir::FuncDef> concrete_func{
        .def = &slice_type.block.symbol_table->look_up_local("new").as<sir::FuncDef>(),
        .generic_args = analyzer.create_array({element_type}),
    };

    std::span<sir::Expr> call_args = analyzer.create_array({data_pointer, length});
    out_expr = sir::create_call(analyzer.get_mod(), concrete_func, call_args);
}

void ExprFinalizer::create_std_optional_some(sir::Concrete<sir::StructDef> specialization, sir::Expr &inout_expr) {
    sir::Concrete<sir::FuncDef> concrete_func{
        .def = &specialization.def->block.symbol_table->look_up_local("new_some").as<sir::FuncDef>(),
        .generic_args = specialization.generic_args,
    };

    std::span<sir::Expr> call_args = analyzer.create_array({inout_expr});
    inout_expr = sir::create_call(analyzer.get_mod(), concrete_func, call_args);
}

void ExprFinalizer::create_std_optional_none(sir::Concrete<sir::StructDef> specialization, sir::Expr &out_expr) {
    sir::Concrete<sir::FuncDef> concrete_func{
        .def = &specialization.def->block.symbol_table->look_up_local("new_none").as<sir::FuncDef>(),
        .generic_args = specialization.generic_args,
    };

    out_expr = sir::create_call(analyzer.get_mod(), concrete_func, {});
}

void ExprFinalizer::create_std_result_success(sir::Concrete<sir::StructDef> specialization, sir::Expr &inout_expr) {
    sir::Concrete<sir::FuncDef> concrete_func{
        .def = &specialization.def->block.symbol_table->look_up_local("new_success").as<sir::FuncDef>(),
        .generic_args = specialization.generic_args,
    };

    std::span<sir::Expr> call_args = analyzer.create_array({inout_expr});
    inout_expr = sir::create_call(analyzer.get_mod(), concrete_func, call_args);
}

void ExprFinalizer::create_std_result_failure(sir::Concrete<sir::StructDef> specialization, sir::Expr &inout_expr) {
    sir::Concrete<sir::FuncDef> concrete_func{
        .def = &specialization.def->block.symbol_table->look_up_local("new_failure").as<sir::FuncDef>(),
        .generic_args = specialization.generic_args,
    };

    std::span<sir::Expr> call_args = analyzer.create_array({inout_expr});
    inout_expr = sir::create_call(analyzer.get_mod(), concrete_func, call_args);
}

void ExprFinalizer::create_std_map(sir::MapLiteral &map_literal, sir::Expr &out_expr) {
    sir::Expr key_type = analyzer.get_resolved_type(map_literal.entries[0].key);
    sir::Expr value_type = analyzer.get_resolved_type(map_literal.entries[0].value);

    sir::Expr entry_type = analyzer.create<sir::TupleExpr>({
        .ast_node = nullptr,
        .type = nullptr,
        .exprs = analyzer.create_array({key_type, value_type}),
    });

    std::span<sir::Expr> entries = analyzer.allocate_array<sir::Expr>(map_literal.entries.size());

    for (unsigned i = 0; i < map_literal.entries.size(); i++) {
        sir::MapLiteralEntry &entry = map_literal.entries[i];

        entries[i] = analyzer.create<sir::TupleExpr>({
            .ast_node = nullptr,
            .type = entry_type,
            .exprs = analyzer.create_array({entry.key, entry.value}),
        });
    }

    sir::Expr array_type = analyzer.create<sir::StaticArrayType>({
        .ast_node = nullptr,
        .base_type = entry_type,
        .length = analyzer.create<sir::IntLiteral>({
            .ast_node = nullptr,
            .type = nullptr,
            .value = static_cast<unsigned>(map_literal.entries.size()),
        }),
    });

    sir::Expr array = analyzer.create<sir::ArrayLiteral>({
        .ast_node = nullptr,
        .type = array_type,
        .values = entries,
    });

    sir::Expr array_pointer = sir::create_unary_ref(analyzer.get_mod(), array);

    sir::Expr data_pointer = analyzer.create<sir::CastExpr>({
        .ast_node = nullptr,
        .type = analyzer.create<sir::PointerType>({
            .ast_node = nullptr,
            .base_type = entry_type,
        }),
        .value = array_pointer,
    });

    sir::Expr length = analyzer.create<sir::IntLiteral>({
        .ast_node = nullptr,
        .type = sir::create_primitive_type(analyzer.get_mod(), sir::Primitive::USIZE),
        .value = static_cast<unsigned>(map_literal.entries.size()),
    });

    sir::StructDef &map_type = *analyzer.std_map_def;
    std::span<sir::Expr> generic_args = analyzer.create_array({key_type, value_type});

    sir::Concrete<sir::FuncDef> concrete_func{
        .def = &map_type.block.symbol_table->look_up_local("__internal_make").as<sir::FuncDef>(),
        .generic_args = generic_args,
    };

    std::span<sir::Expr> call_args = analyzer.create_array({data_pointer, length});
    out_expr = sir::create_call(analyzer.get_mod(), concrete_func, call_args);
}

Result ExprFinalizer::finalize_array_literal_elements(sir::ArrayLiteral &array_literal, sir::Expr element_type) {
    std::vector<sir::Expr *> values;
    values.assign(array_literal.values.size(), nullptr);

    for (unsigned i = 0; i < array_literal.values.size(); i++) {
        values[i] = &array_literal.values[i];
    }

    return finalize_group(values, element_type);
}

Result ExprFinalizer::finalize_struct_literal_fields(sir::StructLiteral &struct_literal) {
    Result result = Result::SUCCESS;

    // TODO: We might be able to to some partial analysis in that case.
    if (struct_literal.type.is<sir::Error>()) {
        return Result::ERROR;
    }

    if (auto concrete_struct = struct_literal.type.match_concrete<sir::StructDef>()) {
        sir::StructDef &struct_def = *concrete_struct->def;

        bool is_layout_overlapping = struct_def.get_layout() == sir::Attributes::Layout::OVERLAPPING;

        if (is_layout_overlapping && struct_literal.entries.size() != 1) {
            analyzer.report_generator.report_err_struct_overlapping_not_one_field(struct_literal);
        }

        std::unordered_map<sir::StructField *, sir::StructLiteralEntry *> initialized_fields;

        for (sir::StructLiteralEntry &entry : struct_literal.entries) {
            entry.field = struct_def.find_field(entry.ident.value);

            if (entry.field) {
                analyzer.add_symbol_use(entry.ident.ast_node, entry.field);
            } else {
                analyzer.report_generator.report_err_no_field(entry.ident, struct_literal.type);
                result = Result::ERROR;
                continue;
            }

            sir::Expr field_type = entry.field->type;

            if (!concrete_struct->generic_args.empty()) {
                sir::Specializer specializer{analyzer.mod->trivial_arena, *concrete_struct};
                field_type = specializer.specialize_expr(field_type);
            }

            if (!is_layout_overlapping) {
                auto prev_init = initialized_fields.find(entry.field);
                if (prev_init != initialized_fields.end()) {
                    analyzer.report_generator.report_err_duplicate_field(struct_literal, entry, *prev_init->second);
                }

                initialized_fields.insert({entry.field, &entry});
            }

            RESULT_MERGE(result, ExprFinalizer{analyzer}.finalize_by_coercion(entry.value, field_type));
        }

        if (!is_layout_overlapping) {
            for (sir::StructField *field : struct_def.fields) {
                if (!initialized_fields.contains(field)) {
                    analyzer.report_generator.report_err_missing_field(struct_literal, *field);
                }
            }
        }

        return result;
    } else {
        return Result::ERROR;
    }
}

Result ExprFinalizer::finalize_map_literal_elements(
    sir::MapLiteral &map_literal,
    sir::Expr key_type,
    sir::Expr value_type
) {
    std::vector<sir::Expr *> keys;
    std::vector<sir::Expr *> values;

    keys.resize(map_literal.entries.size(), nullptr);
    values.resize(map_literal.entries.size(), nullptr);

    for (unsigned i = 0; i < map_literal.entries.size(); i++) {
        keys[i] = &map_literal.entries[i].key;
        values[i] = &map_literal.entries[i].value;
    }

    Result result = Result::SUCCESS;
    RESULT_MERGE(result, finalize_group(keys, key_type));
    RESULT_MERGE(result, finalize_group(values, value_type));
    return result;
}

void ExprFinalizer::check_int_literal_range(sir::IntLiteral &int_literal) {
    if (auto primitive_type = int_literal.type.match<sir::PrimitiveType>()) {
        std::array<LargeInt, 2> range{0, 0};

        switch (primitive_type->primitive) {
            case sir::Primitive::I8:
                range = {std::numeric_limits<std::int8_t>::min(), std::numeric_limits<std::int8_t>::max()};
                break;
            case sir::Primitive::I16:
                range = {std::numeric_limits<std::int16_t>::min(), std::numeric_limits<std::int16_t>::max()};
                break;
            case sir::Primitive::I32:
                range = {std::numeric_limits<std::int32_t>::min(), std::numeric_limits<std::int32_t>::max()};
                break;
            case sir::Primitive::I64:
                range = {std::numeric_limits<std::int64_t>::min(), std::numeric_limits<std::int64_t>::max()};
                break;
            case sir::Primitive::U8:
                range = {std::numeric_limits<std::uint8_t>::min(), std::numeric_limits<std::uint8_t>::max()};
                break;
            case sir::Primitive::U16:
                range = {std::numeric_limits<std::uint16_t>::min(), std::numeric_limits<std::uint16_t>::max()};
                break;
            case sir::Primitive::U32:
                range = {std::numeric_limits<std::uint32_t>::min(), std::numeric_limits<std::uint32_t>::max()};
                break;
            case sir::Primitive::U64: return;   // Taken care of by the parser.
            case sir::Primitive::USIZE: return; // TODO
            case sir::Primitive::F32: ASSERT_UNREACHABLE;
            case sir::Primitive::F64: ASSERT_UNREACHABLE;
            case sir::Primitive::BOOL: ASSERT_UNREACHABLE;
            case sir::Primitive::CHAR: ASSERT_UNREACHABLE;
            case sir::Primitive::ADDR: return; // TODO
            case sir::Primitive::VOID: ASSERT_UNREACHABLE;
        }

        if (int_literal.value < range[0] || int_literal.value > range[1]) {
            analyzer.report_generator.report_err_int_literal_out_of_range(int_literal, range);
        }
    }
}

bool ExprFinalizer::is_type_fluid(sir::Expr value) {
    if (auto dot_expr = value.match<sir::DotExpr>()) {
        return !dot_expr->lhs;
    }

    sir::Expr type = analyzer.get_resolved_type(value);
    return type.is<sir::PseudoType>() || type.is<sir::NeverType>();
}

} // namespace banjo::sema
