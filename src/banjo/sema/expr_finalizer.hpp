#ifndef BANJO_SEMA_EXPR_FINALIZER_H
#define BANJO_SEMA_EXPR_FINALIZER_H

#include "banjo/sema/semantic_analyzer.hpp"
#include "banjo/sir/sir.hpp"

#include <span>

namespace banjo::sema {

class ExprFinalizer {

private:
    SemanticAnalyzer &analyzer;

public:
    ExprFinalizer(SemanticAnalyzer &analyzer);

    Result finalize_by_coercion(sir::Expr &expr, sir::Expr expected_type);
    Result finalize(sir::Expr &expr);
    Result finalize_group(std::span<sir::Expr *> exprs, sir::Expr expected_type = nullptr);

    Result infer_dot_expr_lhs(sir::DotExpr &dot_expr, sir::Expr type, sir::Expr &out_expr);

    Result coerce_never(sir::Expr &inout_expr, sir::Expr type);
    Result coerce_to_reference(sir::Expr &inout_expr, sir::ReferenceType &reference_type);
    Result coerce_to_union(sir::Expr &inout_expr, sir::Expr union_type);
    Result coerce_to_proto_ptr(
        sir::Expr &inout_expr,
        sir::Concrete<sir::ProtoDef> concrete_proto,
        sir::Expr proto_ptr_type
    );
    Result coerce_to_std_optional(sir::Expr &inout_expr, sir::Concrete<sir::StructDef> specialization);
    Result coerce_to_std_result(sir::Expr &inout_expr, sir::Concrete<sir::StructDef> specialization);

    Result finalize_coercion(sir::IntLiteral &int_literal, sir::Expr type);
    Result finalize_coercion(sir::FPLiteral &fp_literal, sir::Expr type);
    Result finalize_coercion(sir::CharLiteral &char_literal, sir::Expr type);
    Result finalize_coercion(sir::NullLiteral &null_literal, sir::Expr type);
    Result finalize_coercion(sir::ArrayLiteral &array_literal, sir::Expr type, sir::Expr &out_expr);
    Result finalize_coercion(sir::StringLiteral &string_literal, sir::Expr type, sir::Expr &out_expr);
    Result finalize_coercion(sir::StructLiteral &struct_literal, sir::Expr type);
    Result finalize_coercion(sir::TupleExpr &tuple_literal, sir::Expr type);
    Result finalize_coercion(sir::MapLiteral &map_literal, sir::Expr type, sir::Expr &out_expr);
    Result finalize_coercion(sir::BinaryExpr &binary_expr, sir::Expr type);
    Result finalize_coercion(sir::UnaryExpr &unary_expr, sir::Expr type);

    Result finalize_default(sir::IntLiteral &int_literal);
    Result finalize_default(sir::FPLiteral &fp_literal);
    Result finalize_default(sir::CharLiteral &char_literal);
    Result finalize_default(sir::NullLiteral &null_literal);
    Result finalize_default(sir::NoneLiteral &none_literal);
    Result finalize_default(sir::UndefinedLiteral &undefined_literal);
    Result finalize_default(sir::ArrayLiteral &array_literal, sir::Expr &out_expr);
    Result finalize_default(sir::StringLiteral &string_literal, sir::Expr &out_expr);
    Result finalize_default(sir::StructLiteral &struct_literal);
    Result finalize_default(sir::TupleExpr &tuple_literal);
    Result finalize_default(sir::MapLiteral &map_literal, sir::Expr &out_expr);
    Result finalize_default(sir::BinaryExpr &binary_expr);
    Result finalize_default(sir::UnaryExpr &unary_expr);
    Result finalize_default(sir::DotExpr &dot_expr);

    void create_std_string(sir::StringLiteral &string_literal, sir::Expr &out_expr);
    void create_std_string_slice(sir::StringLiteral &string_literal, sir::Expr &out_expr);
    void create_std_array(sir::ArrayLiteral &array_literal, const sir::Expr &element_type, sir::Expr &out_expr);
    void create_std_slice(sir::ArrayLiteral &array_literal, const sir::Expr &element_type, sir::Expr &out_expr);
    void create_std_optional_some(sir::Concrete<sir::StructDef> specialization, sir::Expr &inout_expr);
    void create_std_optional_none(sir::Concrete<sir::StructDef> specialization, sir::Expr &out_expr);
    void create_std_result_success(sir::Concrete<sir::StructDef> specialization, sir::Expr &inout_expr);
    void create_std_result_failure(sir::Concrete<sir::StructDef> specialization, sir::Expr &inout_expr);
    void create_std_map(sir::MapLiteral &map_literal, sir::Expr &out_expr);
    Result finalize_array_literal_elements(sir::ArrayLiteral &array_literal, sir::Expr element_type);
    Result finalize_struct_literal_fields(sir::StructLiteral &struct_literal);
    Result finalize_map_literal_elements(sir::MapLiteral &map_literal, sir::Expr key_type, sir::Expr value_type);

    void check_int_literal_range(sir::IntLiteral &int_literal);
    bool is_type_fluid(sir::Expr value);
};

} // namespace banjo::sema

#endif
