#include "expr_ssa_generator.hpp"

#include "banjo/reports/report_texts.hpp"
#include "banjo/sir/magic_methods.hpp"
#include "banjo/sir/sir.hpp"
#include "banjo/sir/sir_match.hpp"
#include "banjo/sir/specializer.hpp"
#include "banjo/ssa/basic_block.hpp"
#include "banjo/ssa/builder.hpp"
#include "banjo/ssa/comparison.hpp"
#include "banjo/ssa/function.hpp"
#include "banjo/ssa/instruction.hpp"
#include "banjo/ssa/operand.hpp"
#include "banjo/ssa/primitive.hpp"
#include "banjo/ssa/virtual_register.hpp"
#include "banjo/ssa_gen/block_ssa_generator.hpp"
#include "banjo/ssa_gen/call_ssa_builder.hpp"
#include "banjo/ssa_gen/deinit_ssa_generator.hpp"
#include "banjo/ssa_gen/ssa_generator_context.hpp"
#include "banjo/ssa_gen/storage_hints.hpp"
#include "banjo/ssa_gen/stored_value.hpp"
#include "banjo/ssa_gen/type_ssa_generator.hpp"
#include "banjo/target/target_data_layout.hpp"
#include "banjo/utils/arena.hpp"
#include "banjo/utils/macros.hpp"

#include <array>
#include <optional>
#include <variant>
#include <vector>

namespace banjo {

ExprSSAGenerator::ExprSSAGenerator(SSAGeneratorContext &ctx) : ctx(ctx) {}

StoredValue ExprSSAGenerator::generate(const sir::Expr &expr) {
    return generate(expr, StorageHints::none());
}

void ExprSSAGenerator::generate_into_dst(const sir::Expr &expr, const ssa::Value &dst) {
    generate(expr, StorageHints::into(dst)).copy_to(dst, ctx);
}

void ExprSSAGenerator::generate_into_dst(const sir::Expr &expr, ssa::VirtualRegister dst) {
    generate_into_dst(expr, ssa::Value::from_register(dst, ssa::Primitive::ADDR));
}

StoredValue ExprSSAGenerator::generate_as_reference(const sir::Expr &expr) {
    return generate(expr, StorageHints::prefer_reference()).turn_into_reference(ctx);
}

StoredValue ExprSSAGenerator::generate(const sir::Expr &expr, const StorageHints &hints) {
    SIR_MATCH_EXPR(
        expr,
        SIR_MATCH_IMPOSSIBLE,                              // empty
        return generate_int_literal(*inner),               // int_literal
        return generate_fp_literal(*inner),                // fp_literal
        return generate_bool_literal(*inner),              // bool_literal
        return generate_char_literal(*inner),              // char_literal
        return generate_null_literal(*inner),              // null_literal
        SIR_MATCH_IMPOSSIBLE,                              // none_literal
        return generate_undefined_literal(*inner),         // undefined_literal
        return generate_array_literal(*inner, hints),      // array_literal
        return generate_string_literal(*inner),            // string_literal
        return generate_struct_literal(*inner, hints),     // struct_literal
        return generate_union_case_literal(*inner, hints), // union_case_literal
        SIR_MATCH_IMPOSSIBLE,                              // map_literal
        SIR_MATCH_IMPOSSIBLE,                              // closure_literal
        return generate_symbol_expr(*inner),               // symbol_expr
        return generate_binary_expr(*inner),               // binary_expr
        return generate_unary_expr(*inner),                // unary_expr
        return generate_cast_expr(*inner),                 // cast_expr
        return generate_index_expr(*inner),                // index_expr
        return generate_call_expr(*inner, hints),          // call_expr
        return generate_field_expr(*inner),                // field_expr
        SIR_MATCH_IMPOSSIBLE,                              // range_expr
        return generate_if_expr(*inner, hints),            // if_expr
        return generate_return_expr(*inner),               // return_expr
        return generate_try_expr(*inner, hints),           // try_expr
        return generate_tuple_expr(*inner, hints),         // tuple_expr
        return generate_coercion_expr(*inner, hints),      // coercion_expr
        return generate_specialize_expr(*inner),           // specialize_expr
        SIR_MATCH_IMPOSSIBLE,                              // primitive_type
        SIR_MATCH_IMPOSSIBLE,                              // pointer_type
        SIR_MATCH_IMPOSSIBLE,                              // static_array_type
        SIR_MATCH_IMPOSSIBLE,                              // func_type
        SIR_MATCH_IMPOSSIBLE,                              // optional_type
        SIR_MATCH_IMPOSSIBLE,                              // result_type
        SIR_MATCH_IMPOSSIBLE,                              // array_type
        SIR_MATCH_IMPOSSIBLE,                              // map_type
        SIR_MATCH_IMPOSSIBLE,                              // closure_type
        SIR_MATCH_IMPOSSIBLE,                              // reference_type
        SIR_MATCH_IMPOSSIBLE,                              // never_type
        SIR_MATCH_IMPOSSIBLE,                              // ident_expr
        SIR_MATCH_IMPOSSIBLE,                              // star_expr
        SIR_MATCH_IMPOSSIBLE,                              // bracket_expr
        SIR_MATCH_IMPOSSIBLE,                              // dot_expr
        SIR_MATCH_IMPOSSIBLE,                              // pseudo_type
        SIR_MATCH_IMPOSSIBLE,                              // meta_access
        return generate_meta_field_expr(*inner, hints),    // meta_field_expr
        SIR_MATCH_IMPOSSIBLE,                              // meta_call_expr
        return generate_init_expr(*inner, hints),          // init_expr
        return generate_move_expr(*inner, hints),          // move_expr
        return generate_deinit_expr(*inner),               // deinit_expr
        return generate_type_check(*inner),                // type_check_expr
        return generate_builtin_expr(*inner),              // builtin_expr
        return generate_placeholder_expr(*inner, hints),   // placeholder_expr
        SIR_MATCH_IMPOSSIBLE                               // error
    );
}

void ExprSSAGenerator::generate_branch(const sir::Expr &expr, CondBranchTargets targets) {
    if (auto binary_expr = expr.match<sir::BinaryExpr>()) {
        sir::Expr type = ctx.resolve_if_generic(binary_expr->lhs.get_type());

        if (type.is_signed_type()) {
            switch (binary_expr->op) {
                case sir::BinaryOp::EQ: generate_int_cmp_branch(*binary_expr, ssa::Comparison::EQ, targets); break;
                case sir::BinaryOp::NE: generate_int_cmp_branch(*binary_expr, ssa::Comparison::NE, targets); break;
                case sir::BinaryOp::GT: generate_int_cmp_branch(*binary_expr, ssa::Comparison::SGT, targets); break;
                case sir::BinaryOp::LT: generate_int_cmp_branch(*binary_expr, ssa::Comparison::SLT, targets); break;
                case sir::BinaryOp::GE: generate_int_cmp_branch(*binary_expr, ssa::Comparison::SGE, targets); break;
                case sir::BinaryOp::LE: generate_int_cmp_branch(*binary_expr, ssa::Comparison::SLE, targets); break;
                case sir::BinaryOp::AND: generate_and_branch(*binary_expr, targets); break;
                case sir::BinaryOp::OR: generate_or_branch(*binary_expr, targets); break;
                default: ASSERT_UNREACHABLE;
            }
        } else if (type.is_unsigned_type()) {
            switch (binary_expr->op) {
                case sir::BinaryOp::EQ: generate_int_cmp_branch(*binary_expr, ssa::Comparison::EQ, targets); break;
                case sir::BinaryOp::NE: generate_int_cmp_branch(*binary_expr, ssa::Comparison::NE, targets); break;
                case sir::BinaryOp::GT: generate_int_cmp_branch(*binary_expr, ssa::Comparison::UGT, targets); break;
                case sir::BinaryOp::LT: generate_int_cmp_branch(*binary_expr, ssa::Comparison::ULT, targets); break;
                case sir::BinaryOp::GE: generate_int_cmp_branch(*binary_expr, ssa::Comparison::UGE, targets); break;
                case sir::BinaryOp::LE: generate_int_cmp_branch(*binary_expr, ssa::Comparison::ULE, targets); break;
                case sir::BinaryOp::AND: generate_and_branch(*binary_expr, targets); break;
                case sir::BinaryOp::OR: generate_or_branch(*binary_expr, targets); break;
                default: ASSERT_UNREACHABLE;
            }
        } else if (type.is_fp_type()) {
            switch (binary_expr->op) {
                case sir::BinaryOp::EQ: generate_fp_cmp_branch(*binary_expr, ssa::Comparison::FEQ, targets); break;
                case sir::BinaryOp::NE: generate_fp_cmp_branch(*binary_expr, ssa::Comparison::FNE, targets); break;
                case sir::BinaryOp::GT: generate_fp_cmp_branch(*binary_expr, ssa::Comparison::FGT, targets); break;
                case sir::BinaryOp::LT: generate_fp_cmp_branch(*binary_expr, ssa::Comparison::FLT, targets); break;
                case sir::BinaryOp::GE: generate_fp_cmp_branch(*binary_expr, ssa::Comparison::FGE, targets); break;
                case sir::BinaryOp::LE: generate_fp_cmp_branch(*binary_expr, ssa::Comparison::FLE, targets); break;
                default: ASSERT_UNREACHABLE;
            }
        } else if (type.match_proto_ptr()) {
            ASSERT(binary_expr->op == sir::BinaryOp::EQ || binary_expr->op == sir::BinaryOp::NE);

            ssa::Value ssa_lhs = generate_as_reference(binary_expr->lhs).get_ptr();
            ssa::Value ssa_rhs = generate_as_reference(binary_expr->rhs).get_ptr();

            ssa::Operand ssa_lhs_self = ctx.append_load(ssa::Primitive::ADDR, ssa_lhs);
            ssa::Operand ssa_rhs_self = ctx.append_load(ssa::Primitive::ADDR, ssa_rhs);

            ssa::Comparison ssa_cmp = binary_expr->op == sir::BinaryOp::EQ ? ssa::Comparison::EQ : ssa::Comparison::NE;
            ctx.append_cjmp(ssa_lhs_self, ssa_cmp, ssa_rhs_self, targets.target_if_true, targets.target_if_false);
        } else {
            switch (binary_expr->op) {
                case sir::BinaryOp::EQ: generate_int_cmp_branch(*binary_expr, ssa::Comparison::EQ, targets); break;
                case sir::BinaryOp::NE: generate_int_cmp_branch(*binary_expr, ssa::Comparison::NE, targets); break;
                case sir::BinaryOp::AND: generate_and_branch(*binary_expr, targets); break;
                case sir::BinaryOp::OR: generate_or_branch(*binary_expr, targets); break;
                default: ASSERT_UNREACHABLE;
            }
        }
    } else if (auto unary_expr = expr.match<sir::UnaryExpr>()) {
        if (unary_expr->op == sir::UnaryOp::NOT) {
            return generate_not_branch(*unary_expr, targets);
        } else {
            return generate_zero_check_branch(expr, targets);
        }
    } else {
        return generate_zero_check_branch(expr, targets);
    }
}

StoredValue ExprSSAGenerator::generate_int_literal(const sir::IntLiteral &int_literal) {
    ssa::Type ssa_type = TypeSSAGenerator(ctx).generate(int_literal.type);
    ssa::Value ssa_immediate = ssa::Value::from_int_immediate(int_literal.value, ssa_type);
    return StoredValue::create_value(ssa_immediate);
}

StoredValue ExprSSAGenerator::generate_fp_literal(const sir::FPLiteral &fp_literal) {
    ssa::Type ssa_type = TypeSSAGenerator(ctx).generate(fp_literal.type);
    ssa::Value ssa_immediate = ssa::Value::from_fp_immediate(fp_literal.value, ssa_type);
    return StoredValue::create_value(ssa_immediate);
}

StoredValue ExprSSAGenerator::generate_bool_literal(const sir::BoolLiteral &bool_literal) {
    unsigned value = bool_literal.value ? 1 : 0;
    ssa::Type ssa_type = TypeSSAGenerator(ctx).generate(bool_literal.type);
    ssa::Value ssa_immediate = ssa::Value::from_int_immediate(value, ssa_type);
    return StoredValue::create_value(ssa_immediate);
}

StoredValue ExprSSAGenerator::generate_char_literal(const sir::CharLiteral &char_literal) {
    unsigned value = static_cast<unsigned>(char_literal.value);
    ssa::Type ssa_type = TypeSSAGenerator(ctx).generate(char_literal.type);
    ssa::Value ssa_immediate = ssa::Value::from_int_immediate(value, ssa_type);
    return StoredValue::create_value(ssa_immediate);
}

StoredValue ExprSSAGenerator::generate_null_literal(const sir::NullLiteral &null_literal) {
    ssa::Type ssa_type = TypeSSAGenerator(ctx).generate(null_literal.type);
    ssa::Value ssa_immediate = ssa::Value::from_int_immediate(0, ssa_type);
    return StoredValue::create_value(ssa_immediate);
}

StoredValue ExprSSAGenerator::generate_undefined_literal(const sir::UndefinedLiteral &undefined_literal) {
    ssa::Type ssa_type = TypeSSAGenerator(ctx).generate(undefined_literal.type);
    return StoredValue::create_undefined(ssa_type);
}

StoredValue ExprSSAGenerator::generate_array_literal(
    const sir::ArrayLiteral &array_literal,
    const StorageHints &hints
) {
    const sir::Expr &element_type = array_literal.type.as<sir::StaticArrayType>().base_type;

    ssa::Type ssa_array_type = TypeSSAGenerator(ctx).generate(array_literal.type);
    ssa::Type ssa_element_type = TypeSSAGenerator(ctx).generate(element_type);
    StoredValue stored_val = StoredValue::alloc(ssa_array_type, hints, ctx);

    for (unsigned i = 0; i < array_literal.values.size(); i++) {
        const sir::Expr &value = array_literal.values[i];
        ssa::VirtualRegister ssa_element_ptr_reg = ctx.append_offsetptr(stored_val.get_ptr(), i, ssa_element_type);
        ssa::Value ssa_element_ptr = ssa::Value::from_register(ssa_element_ptr_reg, ssa::Primitive::ADDR);
        ExprSSAGenerator(ctx).generate_into_dst(value, ssa_element_ptr);
    }

    return stored_val;
}

StoredValue ExprSSAGenerator::generate_string_literal(const sir::StringLiteral &string_literal) {
    ssa::Global *ssa_global;
    std::string value{string_literal.value};

    if (ssa::Global **existing_global = ctx.strings.try_find(value)) {
        ssa_global = *existing_global;
    } else {
        ssa_global = new ssa::Global{
            .name = ctx.next_string_name(),
            .type = ssa::Primitive::ADDR,
            .initial_value = value + '\0',
            .external = false,
        };

        ctx.ssa_mod->add(ssa_global);
        ctx.strings.insert(std::move(value), ssa_global);
    }

    ssa::Value ssa_global_val = ssa::Operand::from_global(ssa_global, ssa::Primitive::ADDR);
    return StoredValue::create_value(ssa_global_val);
}

StoredValue ExprSSAGenerator::generate_struct_literal(
    const sir::StructLiteral &struct_literal,
    const StorageHints &hints
) {
    const sir::StructDef *sir_struct_def = struct_literal.type.as_concrete<sir::StructDef>().def;
    sir::Attributes::Layout layout = sir_struct_def->get_layout();

    ssa::Type ssa_type = TypeSSAGenerator(ctx).generate(struct_literal.type);
    StoredValue stored_val = StoredValue::alloc(ssa_type, hints, ctx);

    for (const sir::StructLiteralEntry &entry : struct_literal.entries) {
        ssa::Value ssa_field_ptr = generate_field_access(stored_val, entry.field->index, layout);
        ExprSSAGenerator(ctx).generate_into_dst(entry.value, ssa_field_ptr);
    }

    return stored_val;
}

StoredValue ExprSSAGenerator::generate_union_case_literal(
    const sir::UnionCaseLiteral &union_case_literal,
    const StorageHints &hints
) {
    ssa::Type ssa_type = TypeSSAGenerator(ctx).generate(union_case_literal.type);
    StoredValue ssa_value = StoredValue::alloc(ssa_type, hints, ctx);

    for (unsigned i = 0; i < union_case_literal.args.size(); i++) {
        ssa::VirtualRegister ssa_field_ptr_reg = ctx.append_memberptr(ssa_value.value_type, ssa_value.get_ptr(), i);
        ssa::Value ssa_field_ptr = ssa::Value::from_register(ssa_field_ptr_reg, ssa::Primitive::ADDR);
        ExprSSAGenerator(ctx).generate_into_dst(union_case_literal.args[i], ssa_field_ptr);
    }

    return ssa_value;
}

StoredValue ExprSSAGenerator::generate_symbol_expr(const sir::SymbolExpr &symbol_expr) {
    ASSERT(symbol_expr.type == const_cast<sir::Symbol &>(symbol_expr.symbol).get_type());

    if (auto func_def = symbol_expr.symbol.match<sir::FuncDef>()) {
        ssa::Function *ssa_func = ctx.ssa_funcs.find(func_def);
        ssa::Value ssa_value = ssa::Value::from_func(ssa_func, ssa::Primitive::ADDR);
        return StoredValue::create_value(ssa_value);
    } else if (auto func_impl = symbol_expr.symbol.match<sir::DefaultMethod>()) {
        ssa::Function *ssa_func = ctx.ssa_impl_funcs.find(func_impl);
        ssa::Value ssa_value = ssa::Value::from_func(ssa_func, ssa::Primitive::ADDR);
        return StoredValue::create_value(ssa_value);
    } else if (auto native_func_decl = symbol_expr.symbol.match<sir::NativeFuncDecl>()) {
        ssa::FunctionDecl *ssa_func = ctx.ssa_native_funcs[native_func_decl];
        ssa::Value ssa_value = ssa::Value::from_extern_func(ssa_func, ssa::Primitive::ADDR);
        return StoredValue::create_value(ssa_value);
    } else if (auto const_def = symbol_expr.symbol.match<sir::ConstDef>()) {
        return generate(const_def->value);
    } else if (auto var_decl = symbol_expr.symbol.match<sir::VarDecl>()) {
        unsigned index = ctx.ssa_globals[var_decl];
        ssa::Global *ssa_global = ctx.ssa_mod->get_globals()[index];
        ssa::Type ssa_type = TypeSSAGenerator(ctx).generate(var_decl->type);
        ssa::Value ssa_ptr = ssa::Value::from_global(ssa_global, ssa::Primitive::ADDR);
        return StoredValue::create_reference(ssa_ptr, ssa_type);
    } else if (auto native_var_decl = symbol_expr.symbol.match<sir::NativeVarDecl>()) {
        unsigned index = ctx.ssa_extern_globals[native_var_decl];
        ssa::GlobalDecl *ssa_extern_global = ctx.ssa_mod->get_external_globals()[index];
        ssa::Type ssa_type = TypeSSAGenerator(ctx).generate(native_var_decl->type);
        ssa::Value ssa_ptr = ssa::Value::from_extern_global(ssa_extern_global, ssa::Primitive::ADDR);
        return StoredValue::create_reference(ssa_ptr, ssa_type);
    } else if (auto enum_variant = symbol_expr.symbol.match<sir::EnumVariant>()) {
        return generate(enum_variant->value).turn_into_value(ctx);
    } else if (auto local = symbol_expr.symbol.match<sir::Local>()) {
        ssa::VirtualRegister reg = ctx.ssa_local_regs.at(local);
        ssa::Type ssa_type = TypeSSAGenerator(ctx).generate(local->type);
        ssa::Value ssa_ptr = ssa::Value::from_register(reg, ssa::Primitive::ADDR);
        return StoredValue::create_reference(ssa_ptr, ssa_type);
    } else if (auto param = symbol_expr.symbol.match<sir::Param>()) {
        return generate_param_expr(*param);
    } else if (auto generic_param = symbol_expr.symbol.match<sir::GenericParam>()) {
        sir::Expr generic_arg = ctx.get_generic_arg(*generic_param);
        return generate(generic_arg);
    } else {
        ASSERT_UNREACHABLE;
    }
}

StoredValue ExprSSAGenerator::generate_param_expr(const sir::Param &param) {
    ssa::VirtualRegister slot = ctx.ssa_param_slots.at(ctx.get_func_context().ssa_func).at(&param);
    ssa::Type ssa_type = TypeSSAGenerator(ctx).generate(param.type);
    ssa::Value ssa_ptr = ssa::Value::from_register(slot, ssa::Primitive::ADDR);

    target::ArgPassMethod pass_method = ctx.target->get_data_layout().get_arg_pass_method(ssa_type);
    StoredValue ssa_value;

    if (pass_method.via_pointer) {
        ssa::Value ssa_loaded_ptr = ctx.append_load(ssa::Primitive::ADDR, ssa_ptr);
        ssa_value = StoredValue::create_reference(ssa_loaded_ptr, ssa_type);
    } else {
        ssa_value = StoredValue::create_reference(ssa_ptr, ssa_type);
    }

    return ssa_value;
}

StoredValue ExprSSAGenerator::generate_binary_expr(const sir::BinaryExpr &binary_expr) {
    switch (binary_expr.op) {
        case sir::BinaryOp::EQ:
        case sir::BinaryOp::NE:
        case sir::BinaryOp::GT:
        case sir::BinaryOp::LT:
        case sir::BinaryOp::GE:
        case sir::BinaryOp::LE:
        case sir::BinaryOp::AND:
        case sir::BinaryOp::OR: return generate_bool_expr(const_cast<sir::BinaryExpr *>(&binary_expr));
        default: break;
    }

    ssa::Value ssa_lhs = generate(binary_expr.lhs).turn_into_value(ctx).get_value();
    ssa::Value ssa_rhs = generate(binary_expr.rhs).turn_into_value(ctx).get_value();
    ssa::VirtualRegister reg;

    sir::Expr lhs_type = ctx.resolve_if_generic(binary_expr.lhs.get_type());

    if (lhs_type.is_int_type()) {
        bool is_unsigned = lhs_type.is_unsigned_type();
        ssa::Opcode ssa_op;

        switch (binary_expr.op) {
            case sir::BinaryOp::ADD: ssa_op = ssa::Opcode::ADD; break;
            case sir::BinaryOp::SUB: ssa_op = ssa::Opcode::SUB; break;
            case sir::BinaryOp::MUL: ssa_op = ssa::Opcode::MUL; break;
            case sir::BinaryOp::DIV: ssa_op = is_unsigned ? ssa::Opcode::UDIV : ssa::Opcode::SDIV; break;
            case sir::BinaryOp::MOD: ssa_op = is_unsigned ? ssa::Opcode::UREM : ssa::Opcode::SREM; break;
            case sir::BinaryOp::BIT_AND: ssa_op = ssa::Opcode::AND; break;
            case sir::BinaryOp::BIT_OR: ssa_op = ssa::Opcode::OR; break;
            case sir::BinaryOp::BIT_XOR: ssa_op = ssa::Opcode::XOR; break;
            case sir::BinaryOp::SHL: ssa_op = ssa::Opcode::LSHL; break;
            case sir::BinaryOp::SHR: ssa_op = is_unsigned ? ssa::Opcode::LSHR : ssa::Opcode::ASHR; break;
            default: ASSERT_UNREACHABLE;
        }

        reg = ctx.next_vreg();
        ctx.get_ssa_block()->append({ssa_op, reg, {ssa_lhs, ssa_rhs}});
    } else if (lhs_type.is_fp_type()) {
        ssa::Opcode ssa_op;

        switch (binary_expr.op) {
            case sir::BinaryOp::ADD: ssa_op = ssa::Opcode::FADD; break;
            case sir::BinaryOp::SUB: ssa_op = ssa::Opcode::FSUB; break;
            case sir::BinaryOp::MUL: ssa_op = ssa::Opcode::FMUL; break;
            case sir::BinaryOp::DIV: ssa_op = ssa::Opcode::FDIV; break;
            default: ASSERT_UNREACHABLE;
        }

        reg = ctx.next_vreg();
        ctx.get_ssa_block()->append({ssa_op, reg, {ssa_lhs, ssa_rhs}});
    } else if (auto pointer_type = lhs_type.match<sir::PointerType>()) {
        ssa::Type ssa_base_type = TypeSSAGenerator(ctx).generate(pointer_type->base_type);
        reg = generate_pointer_expr(binary_expr.op, ssa_lhs, ssa_rhs, ssa_base_type);
    } else if (lhs_type.is_primitive_type(sir::Primitive::ADDR)) {
        reg = generate_pointer_expr(binary_expr.op, ssa_lhs, ssa_rhs, ssa::Primitive::U8);
    } else {
        ASSERT_UNREACHABLE;
    }

    ssa::Type ssa_type = TypeSSAGenerator(ctx).generate(binary_expr.type);
    return StoredValue::create_value(reg, ssa_type);
}

StoredValue ExprSSAGenerator::generate_unary_expr(const sir::UnaryExpr &unary_expr) {
    switch (unary_expr.op) {
        case sir::UnaryOp::NEG: return generate_neg(unary_expr);
        case sir::UnaryOp::BIT_NOT: return generate_bit_not(unary_expr);
        case sir::UnaryOp::ADDR: return generate_ref(unary_expr);
        case sir::UnaryOp::DEREF: return generate_deref(unary_expr);
        case sir::UnaryOp::NOT: return generate_bool_expr(const_cast<sir::UnaryExpr *>(&unary_expr));
        case sir::UnaryOp::REF: ASSERT_UNREACHABLE;
        case sir::UnaryOp::REF_MUT: ASSERT_UNREACHABLE;
        case sir::UnaryOp::SHARE: ASSERT_UNREACHABLE;
    }
}

StoredValue ExprSSAGenerator::generate_neg(const sir::UnaryExpr &unary_expr) {
    ssa::Value ssa_val = generate(unary_expr.value).turn_into_value(ctx).get_value();
    ssa::VirtualRegister ssa_out_reg = ctx.next_vreg();

    sir::Expr value_type = ctx.resolve_if_generic(unary_expr.value.get_type());

    if (value_type.is_int_type()) {
        ssa::Value ssa_zero = ssa::Value::from_int_immediate(0, ssa_val.get_type());
        ctx.get_ssa_block()->append(ssa::Instruction(ssa::Opcode::SUB, ssa_out_reg, {ssa_zero, ssa_val}));
    } else if (value_type.is_fp_type()) {
        ssa::Value ssa_zero = ssa::Value::from_fp_immediate(0.0, ssa_val.get_type());
        ctx.get_ssa_block()->append(ssa::Instruction(ssa::Opcode::FSUB, ssa_out_reg, {ssa_zero, ssa_val}));
    } else {
        ASSERT_UNREACHABLE;
    }

    ssa::Value ssa_out_val = ssa::Value::from_register(ssa_out_reg, ssa_val.get_type());
    return StoredValue::create_value(ssa_out_val);
}

StoredValue ExprSSAGenerator::generate_bit_not(const sir::UnaryExpr &unary_expr) {
    ssa::Value ssa_val = generate(unary_expr.value).turn_into_value(ctx).get_value();
    unsigned size = ctx.target->get_data_layout().get_size(ssa_val.get_type());

    std::uint64_t immediate;

    switch (size) {
        case 0: immediate = 0; break; // TODO
        case 1: immediate = 0xFF; break;
        case 2: immediate = 0xFFFF; break;
        case 4: immediate = 0xFFFFFFFF; break;
        case 8: immediate = 0xFFFFFFFFFFFFFFFF; break;
    }

    ssa::Value ssa_imm = ssa::Value::from_int_immediate(immediate, ssa_val.get_type());

    ssa::VirtualRegister ssa_out_reg = ctx.next_vreg();
    ctx.get_ssa_block()->append(ssa::Instruction(ssa::Opcode::XOR, ssa_out_reg, {ssa_imm, ssa_val}));
    ssa::Value ssa_out_val = ssa::Value::from_register(ssa_out_reg, ssa_val.get_type());

    return StoredValue::create_value(ssa_out_val);
}

StoredValue ExprSSAGenerator::generate_ref(const sir::UnaryExpr &unary_expr) {
    StoredValue ssa_val = generate_as_reference(unary_expr.value);
    return StoredValue::create_value(ssa_val.get_ptr());
}

StoredValue ExprSSAGenerator::generate_deref(const sir::UnaryExpr &unary_expr) {
    StoredValue ssa_val = generate(unary_expr.value).try_turn_into_value(ctx);
    ssa::Type ssa_type = TypeSSAGenerator(ctx).generate(unary_expr.type);
    return StoredValue::create_reference(ssa_val.value_or_ptr, ssa_type);
}

StoredValue ExprSSAGenerator::generate_cast_expr(const sir::CastExpr &cast_expr) {
    sir::Expr sir_type_from = ctx.resolve_if_generic(cast_expr.value.get_type());
    sir::Expr sir_type_to = ctx.resolve_if_generic(cast_expr.type);

    ssa::Value ssa_val_from = generate(cast_expr.value).turn_into_value(ctx).get_value();
    unsigned size_from = ctx.target->get_data_layout().get_size(ssa_val_from.get_type());
    bool is_from_fp = sir_type_from.is_fp_type();

    ssa::Type ssa_type_to = TypeSSAGenerator(ctx).generate(sir_type_to);
    unsigned size_to = ctx.target->get_data_layout().get_size(ssa_type_to);
    bool is_to_fp = sir_type_to.is_fp_type();

    if (size_from == size_to && is_from_fp == is_to_fp) {
        return StoredValue::create_value(ssa_val_from);
    }

    if (ssa_val_from.is_int_immediate()) {
        ssa::Value immediate;

        if (!is_to_fp) {
            immediate = ssa_val_from.with_type(ssa_type_to);
        } else if (ssa_val_from.get_int_immediate().is_positive()) {
            immediate = ssa::Value::from_fp_immediate(ssa_val_from.get_int_immediate().get_magnitude(), ssa_type_to);
        } else if (ssa_val_from.get_int_immediate().is_negative()) {
            immediate = ssa::Value::from_fp_immediate(-ssa_val_from.get_int_immediate().get_magnitude(), ssa_type_to);
        }

        return StoredValue::create_value(immediate);
    }

    ssa::Opcode ssa_op;

    if (is_from_fp) {
        if (is_to_fp) {
            ssa_op = size_to > size_from ? ssa::Opcode::FPROMOTE : ssa::Opcode::FDEMOTE;
        } else {
            ssa_op = sir_type_to.is_signed_type() ? ssa::Opcode::FTOS : ssa::Opcode::FTOU;
        }
    } else {
        if (is_to_fp) {
            ssa_op = sir_type_from.is_signed_type() ? ssa::Opcode::STOF : ssa::Opcode::UTOF;
        } else if (size_to > size_from) {
            ssa_op = sir_type_from.is_signed_type() ? ssa::Opcode::SEXTEND : ssa::Opcode::UEXTEND;
        } else {
            ssa_op = ssa::Opcode::TRUNCATE;
        }
    }

    ssa::VirtualRegister ssa_reg_out = ctx.next_vreg();
    ssa::Value ssa_type_val = ssa::Value::from_type(ssa_type_to);
    ctx.get_ssa_block()->append(ssa::Instruction(ssa_op, ssa_reg_out, {ssa_val_from, ssa_type_val}));

    ssa::Value ssa_val_out = ssa::Value::from_register(ssa_reg_out, ssa_type_to);
    return StoredValue::create_value(ssa_val_out);
}

StoredValue ExprSSAGenerator::generate_index_expr(const sir::IndexExpr &index_expr) {
    const sir::Expr &base_type = ctx.resolve_if_generic(index_expr.base.get_type());
    ssa::Type ssa_type = TypeSSAGenerator(ctx).generate(index_expr.type);
    ssa::Value ssa_offset = generate(index_expr.index).turn_into_value(ctx).get_value();

    if (base_type.is<sir::PointerType>()) {
        ssa::Value ssa_base = generate(index_expr.base).turn_into_value(ctx).get_value();
        ssa::VirtualRegister ssa_reg = ctx.append_offsetptr(ssa_base, ssa_offset, ssa_type);
        return StoredValue::create_reference(ssa::Value::from_register(ssa_reg, ssa::Primitive::ADDR), ssa_type);
    } else if (base_type.is<sir::StaticArrayType>()) {
        ssa::Value ssa_base = generate(index_expr.base).get_ptr();
        ssa::VirtualRegister ssa_reg = ctx.append_offsetptr(ssa_base, ssa_offset, ssa_type);
        return StoredValue::create_reference(ssa::Value::from_register(ssa_reg, ssa::Primitive::ADDR), ssa_type);
    } else {
        ASSERT_UNREACHABLE;
    }
}

StoredValue ExprSSAGenerator::generate_call_expr(const sir::CallExpr &call_expr, const StorageHints &hints) {
    std::optional<ssa::Value> ssa_proto_self;

    sir::Symbol callee_symbol = nullptr;
    std::optional<sir::Concrete<sir::ProtoDef>> concrete_proto;

    if (auto concrete_func = call_expr.callee.match_concrete<sir::FuncDef>()) {
        sir::FuncDef &func_def = *concrete_func->def;
        callee_symbol = &func_def;

        if (func_def.parent.is<sir::ProtoDef>() && func_def.is_method()) {
            concrete_proto = {&func_def.parent.as<sir::ProtoDef>(), concrete_func->generic_args};
        }
    } else if (auto concrete_func = call_expr.callee.match_concrete<sir::FuncDecl>()) {
        sir::FuncDecl &func_decl = *concrete_func->def;
        callee_symbol = &func_decl;

        if (func_decl.parent.is<sir::ProtoDef>() && func_decl.is_method()) {
            concrete_proto = {&func_decl.parent.as<sir::ProtoDef>(), concrete_func->generic_args};
        }
    } else if (auto placeholder_expr = call_expr.callee.match<sir::PlaceholderExpr>()) {
        if (auto generic_method = std::get_if<sir::PlaceholderExpr::GenericMethod>(&placeholder_expr->kind)) {
            if (generic_method->proto_def->role == sir::ProtoDef::Role::COPY) {
                sir::Expr arg = call_expr.args[0].as<sir::UnaryExpr>().value;
                bool call_method = false;

                sir::Expr arg_type = ctx.resolve_if_generic(arg.get_type());

                if (auto struct_def = arg_type.match_concrete<sir::StructDef>()) {
                    call_method = struct_def->def->has_impl_for(*generic_method->proto_def);
                }

                if (!call_method) {
                    return generate(arg);
                }
            }
        }
    }

    ssa::Type ssa_type = TypeSSAGenerator(ctx).generate(call_expr.type);
    CallSSABuilder ssa_builder{ctx, ssa_type, hints};

    if (concrete_proto && ctx.get_func_context().sir_func->parent == concrete_proto->def) {
        std::string_view name = callee_symbol.get_ident().value;
        sir::Symbol symbol = ctx.self_type.get_decl_block()->symbol_table->look_up(name);

        if (auto func_def = symbol.match<sir::FuncDef>()) {
            ssa::Function *ssa_func = ctx.ssa_funcs.find(func_def);
            ssa::Value ssa_value = ssa::Value::from_func(ssa_func, ssa::Primitive::ADDR);
            ssa_builder.set_callee(StoredValue::create_value(ssa_value).get_value());
        } else if (auto func_def = symbol.match<sir::DefaultMethod>()) {
            ssa::Function *ssa_func = ctx.ssa_impl_funcs.find(func_def);
            ssa::Value ssa_value = ssa::Value::from_func(ssa_func, ssa::Primitive::ADDR);
            ssa_builder.set_callee(StoredValue::create_value(ssa_value).get_value());
        } else {
            ASSERT_UNREACHABLE;
        }
    } else if (concrete_proto) {
        utils::Arena arena;

        if (auto specialization = ctx.get_specialization()) {
            sir::Specializer specializer{arena, specialization->params, specialization->args};
            concrete_proto->generic_args = specializer.specialize_expr_list(concrete_proto->generic_args);
        }

        unsigned index = *concrete_proto->def->find_method(callee_symbol.get_ident().value);
        ssa::Type vtable_type = ctx.ssa_proto_vtable_types.find(*concrete_proto);

        ssa_proto_self = generate(call_expr.args[0]).turn_into_reference(ctx).get_ptr();

        ssa::Value vtable_ptr_ptr = ctx.append_memberptr_val(ctx.get_fat_pointer_type(), *ssa_proto_self, 1);
        ssa::Value vtable_ptr = ctx.append_load(ssa::Primitive::ADDR, vtable_ptr_ptr);
        ssa::Value proto_func_ptr = ctx.append_memberptr_val(vtable_type, vtable_ptr, index);
        ssa_builder.set_callee(ctx.append_load(ssa::Primitive::ADDR, proto_func_ptr));
    } else {
        ssa_builder.set_callee(generate(call_expr.callee).turn_into_value(ctx).get_value());
    }

    if (ssa_proto_self) {
        ssa::Value data_ptr_ptr = ctx.append_memberptr_val(ctx.get_fat_pointer_type(), *ssa_proto_self, 0);
        ssa::Value data_ptr = ctx.append_load(ssa::Primitive::ADDR, data_ptr_ptr);
        ssa_builder.add_arg(StoredValue::create_value(data_ptr));
    }

    for (unsigned i = ssa_proto_self ? 1 : 0; i < call_expr.args.size(); i++) {
        ssa_builder.add_arg(generate(call_expr.args[i]));
    }

    if (auto native_func = call_expr.callee.match_symbol<sir::NativeFuncDecl>()) {
        if (native_func->attrs && native_func->attrs->c_variadic) {
            ssa_builder.make_variadic(native_func->type.params.size());
        }
    }

    return ssa_builder.generate();
}

StoredValue ExprSSAGenerator::generate_field_expr(const sir::FieldExpr &field_expr) {
    sir::Attributes::Layout base_type_layout = get_type_layout(field_expr.base.get_type());

    StoredValue ssa_lhs = ExprSSAGenerator(ctx).generate_as_reference(field_expr.base);
    ssa::Value ssa_field_ptr = generate_field_access(ssa_lhs, field_expr.field_index, base_type_layout);
    ssa::Type ssa_type = TypeSSAGenerator(ctx).generate(field_expr.type);

    return StoredValue::create_reference(ssa_field_ptr, ssa_type);
}

StoredValue ExprSSAGenerator::generate_if_expr(const sir::IfExpr &if_expr, const StorageHints &hints) {
    std::vector<unsigned> branches;
    std::optional<unsigned> else_branch;

    if (if_expr.else_branch) {
        else_branch = if_expr.cond_branches.size();
    }

    for (unsigned i = 0; i < if_expr.cond_branches.size(); i++) {
        const sir::IfCondBranch &sir_branch = if_expr.cond_branches[i];

        if (auto type_check_expr = sir_branch.condition.match<sir::TypeCheckExpr>()) {
            if (ctx.is_type_check_satisfied(*type_check_expr)) {
                else_branch = i;
                break;
            }
        } else {
            branches.push_back(i);
        }
    }

    ssa::BasicBlockIter ssa_end_block;

    if (!branches.empty()) {
        ssa_end_block = ctx.create_block();
    }

    StoredValue stored_val = StoredValue::create_value({});
    ssa::Value *dst = nullptr;

    if (if_expr.type) {
        ssa::Type ssa_type = TypeSSAGenerator{ctx}.generate(if_expr.type);
        stored_val = StoredValue::alloc(ssa_type, hints, ctx);
        dst = &stored_val.value_or_ptr;
    }

    for (unsigned i = 0; i < branches.size(); i++) {
        const sir::IfCondBranch &sir_branch = if_expr.cond_branches[branches[i]];
        bool is_final_branch = i == branches.size() - 1 && !else_branch;

        ssa::BasicBlockIter ssa_next_block = is_final_branch ? nullptr : ctx.create_block();
        ssa::BasicBlockIter ssa_target_if_true = ctx.create_block();
        ssa::BasicBlockIter ssa_target_if_false = is_final_branch ? ssa_end_block : ssa_next_block;

        ExprSSAGenerator{ctx}.generate_branch(sir_branch.condition, {ssa_target_if_true, ssa_target_if_false});
        DeinitSSAGenerator{ctx}.generate_deferred_deinits();

        ctx.append_block(ssa_target_if_true);
        BlockSSAGenerator{ctx}.generate_block(*sir_branch.block, dst);
        ctx.append_jmp(ssa_end_block);

        if (!is_final_branch) {
            ctx.append_block(ssa_next_block);
        }
    }

    if (else_branch) {
        sir::Block *block;

        if (*else_branch == if_expr.cond_branches.size()) {
            block = if_expr.else_branch->block;
        } else {
            block = if_expr.cond_branches[*else_branch].block;
        }

        BlockSSAGenerator{ctx}.generate_block(*block, dst);

        if (!branches.empty()) {
            ctx.append_jmp(ssa_end_block);
        }
    }

    if (!branches.empty()) {
        ctx.append_block(ssa_end_block);
    }

    return stored_val;
}

StoredValue ExprSSAGenerator::generate_return_expr(const sir::ReturnExpr &return_expr) {
    SSAGeneratorContext::FuncContext &func_context = ctx.get_func_context();

    if (return_expr.value) {
        ExprSSAGenerator{ctx}.generate_into_dst(return_expr.value, ctx.get_func_context().ssa_return_slot);
    }

    DeinitSSAGenerator{ctx}.generate_deferred_deinits();

    for (auto iter = func_context.sir_scopes.rbegin(); iter != func_context.sir_scopes.rend(); ++iter) {
        DeinitSSAGenerator{ctx}.generate_block_deinit(**iter);
    }

    ctx.append_jmp(ctx.get_func_context().ssa_func_exit);

    // TODO
    return StoredValue::create_undefined(ssa::Primitive::I32);
}

StoredValue ExprSSAGenerator::generate_try_expr(const sir::TryExpr &try_expr, const StorageHints &hints) {
    utils::Arena arena;

    sir::Concrete<sir::StructDef> struct_def = try_expr.value.get_type().as_concrete<sir::StructDef>();
    sir::SymbolTable &symbol_table = *struct_def.def->block.symbol_table;

    ssa::Type ssa_type = TypeSSAGenerator{ctx}.generate(try_expr.type);
    ssa::Type ssa_error_type = TypeSSAGenerator{ctx}.generate(struct_def.generic_args[1]);
    std::optional<StoredValue> dst;

    sir::FuncDef &unwrap_func = symbol_table.look_up_local("unwrap").as<sir::FuncDef>();
    sir::FuncDef &unwrap_error_func = symbol_table.look_up_local("unwrap_error").as<sir::FuncDef>();

    sir::Concrete<sir::FuncDef> concrete_unwrap_func{&unwrap_func, struct_def.generic_args};
    sir::Concrete<sir::FuncDef> concrete_unwrap_error_func{&unwrap_error_func, struct_def.generic_args};

    ssa::BasicBlockIter ssa_error_branch = ctx.create_block();
    ssa::BasicBlockIter ssa_unwrap_branch = ctx.create_block();
    ssa::BasicBlockIter ssa_end_branch = nullptr;

    StoredValue ssa_ptr = ExprSSAGenerator(ctx).generate_as_reference(try_expr.value);
    ssa::Operand ssa_flag = ctx.append_load(ssa::Primitive::U8, ssa_ptr.get_ptr());
    ssa::Operand ssa_false = ssa::Operand::from_int_immediate(0, ssa::Primitive::U8);

    ctx.append_cjmp(ssa_flag, ssa::Comparison::NE, ssa_false, ssa_unwrap_branch, ssa_error_branch);
    ctx.append_block(ssa_error_branch);

    if (try_expr.except_branch) {
        ssa_end_branch = ctx.create_block();

        BlockSSAGenerator{ctx}.generate_block_allocas(*try_expr.except_branch->block);

        CallSSABuilder{ctx, ssa_error_type, StorageHints::none()}
            .set_callee(ssa::Operand::from_func(ctx.ssa_funcs.find(concrete_unwrap_error_func)))
            .add_arg(ssa_ptr)
            .generate()
            .copy_to(ctx.ssa_local_regs.at(&try_expr.except_branch->local), ctx);

        dst = StoredValue::alloc(ssa_type, hints, ctx);
        BlockSSAGenerator{ctx}.generate_block_body(*try_expr.except_branch->block, &dst->value_or_ptr);
        ctx.append_jmp(ssa_end_branch);
    } else if (try_expr.else_branch) {
        ssa_end_branch = ctx.create_block();

        dst = StoredValue::alloc(ssa_type, hints, ctx);
        BlockSSAGenerator{ctx}.generate_block(*try_expr.else_branch->block, &dst->value_or_ptr);
        ctx.append_jmp(ssa_end_branch);
    } else {
        sir::Concrete<sir::StructDef> return_struct_def = try_expr.return_type.as_concrete<sir::StructDef>();
        sir::SymbolTable &return_struct_symbol_table = *return_struct_def.def->block.symbol_table;

        sir::FuncDef &error_init_func = return_struct_symbol_table.look_up_local("new_failure").as<sir::FuncDef>();
        sir::Concrete<sir::FuncDef> concrete_error_init_func{&error_init_func, return_struct_def.generic_args};

        StoredValue ssa_error = CallSSABuilder{ctx, ssa_error_type, StorageHints::none()}
                                    .set_callee(ssa::Operand::from_func(ctx.ssa_funcs.find(concrete_unwrap_error_func)))
                                    .add_arg(ssa_ptr)
                                    .generate();

        sir::Expr concrete_result_type =
            sir::Specializer{arena, return_struct_def}.specialize_expr(error_init_func.type.return_type);
        ssa::Type ssa_result_type = TypeSSAGenerator(ctx).generate(concrete_result_type);
        ssa::VirtualRegister ssa_return_slot = ctx.get_func_context().ssa_return_slot;

        CallSSABuilder{ctx, ssa_result_type, StorageHints::into(ssa_return_slot)}
            .set_callee(ssa::Operand::from_func(ctx.ssa_funcs.find(concrete_error_init_func)))
            .add_arg(ssa_error)
            .generate()
            .copy_to(ssa_return_slot, ctx);

        ctx.append_jmp(ctx.get_func_context().ssa_func_exit);
    }

    ctx.append_block(ssa_unwrap_branch);

    if (ssa_end_branch) {
        CallSSABuilder{ctx, ssa_type, hints}
            .set_callee(ssa::Operand::from_func(ctx.ssa_funcs.find(concrete_unwrap_func)))
            .add_arg(ssa_ptr)
            .generate()
            .copy_to(dst->value_or_ptr, ctx);

        ctx.append_jmp(ssa_end_branch);
        ctx.append_block(ssa_end_branch);
        return *dst;
    } else {
        return CallSSABuilder{ctx, ssa_type, hints}
            .set_callee(ssa::Operand::from_func(ctx.ssa_funcs.find(concrete_unwrap_func)))
            .add_arg(ssa_ptr)
            .generate();
    }
}

StoredValue ExprSSAGenerator::generate_tuple_expr(const sir::TupleExpr &tuple_expr, const StorageHints &hints) {
    ssa::Type ssa_type = TypeSSAGenerator(ctx).generate(tuple_expr.type);
    StoredValue stored_val = StoredValue::alloc(ssa_type, hints, ctx);

    for (unsigned i = 0; i < tuple_expr.exprs.size(); i++) {
        const sir::Expr &expr = tuple_expr.exprs[i];
        ssa::VirtualRegister ssa_field_ptr_reg = ctx.append_memberptr(stored_val.value_type, stored_val.get_ptr(), i);
        ssa::Value ssa_field_ptr = ssa::Value::from_register(ssa_field_ptr_reg, ssa::Primitive::ADDR);
        ExprSSAGenerator(ctx).generate_into_dst(expr, ssa_field_ptr);
    }

    return stored_val;
}

StoredValue ExprSSAGenerator::generate_coercion_expr(
    const sir::CoercionExpr &coercion_expr,
    const StorageHints &hints
) {
    ssa::Type ssa_type = TypeSSAGenerator(ctx).generate(coercion_expr.type);

    if (auto union_def = coercion_expr.type.match_symbol<sir::UnionDef>()) {
        sir::UnionCase &union_case = coercion_expr.value.get_type().as_symbol<sir::UnionCase>();
        StoredValue stored_val = StoredValue::alloc(ssa_type, hints, ctx);

        unsigned tag = union_def->get_index(union_case);
        ssa::VirtualRegister ssa_tag_ptr_reg = ctx.append_memberptr(stored_val.value_type, stored_val.get_ptr(), 0);
        ssa::VirtualRegister ssa_data_ptr_reg = ctx.append_memberptr(stored_val.value_type, stored_val.get_ptr(), 1);

        ctx.append_store(ssa::Operand::from_int_immediate(tag, ssa::Primitive::U32), ssa_tag_ptr_reg);
        ExprSSAGenerator(ctx).generate_into_dst(coercion_expr.value, ssa_data_ptr_reg);
        return stored_val;
    } else if (auto concrete_proto = coercion_expr.type.match_proto_ptr()) {
        sir::Expr base_type = coercion_expr.value.get_type().as<sir::PointerType>().base_type;
        base_type = ctx.resolve_if_generic(base_type);

        sir::StructDef &struct_def = const_cast<sir::StructDef &>(base_type.as_symbol<sir::StructDef>());

        std::optional<unsigned> impl_index;

        for (unsigned i = 0; i < struct_def.impls.size(); i++) {
            if (concrete_proto == struct_def.impls[i].match_concrete<sir::ProtoDef>()) {
                impl_index = i;
            }
        }

        StoredValue stored_val = StoredValue::alloc(ssa_type, hints, ctx);

        ssa::VirtualRegister ssa_data_ptr_reg = ctx.append_memberptr(stored_val.value_type, stored_val.get_ptr(), 0);
        ExprSSAGenerator(ctx).generate_into_dst(coercion_expr.value, ssa_data_ptr_reg);

        ssa::VirtualRegister ssa_vtable_ptr_reg = ctx.append_memberptr(stored_val.value_type, stored_val.get_ptr(), 1);
        const std::vector<unsigned> &vtables = ctx.create_vtables(struct_def);

        if (!vtables.empty()) {
            ASSERT(impl_index);

            unsigned vtable_global_index = vtables[*impl_index];
            ssa::Global *vtable_global = ctx.ssa_mod->get_globals()[vtable_global_index];
            ctx.append_store(ssa::Operand::from_global(vtable_global, ssa::Primitive::ADDR), ssa_vtable_ptr_reg);
        } else {
            ctx.append_store(ssa::Operand::from_int_immediate(0, ssa::Primitive::ADDR), ssa_vtable_ptr_reg);
        }

        return stored_val;
    } else {
        return generate(coercion_expr.value, hints);
    }
}

StoredValue ExprSSAGenerator::generate_specialize_expr(const sir::SpecializeExpr &specialize_expr) {
    utils::Arena arena;
    std::span<sir::Expr> args = specialize_expr.args;

    if (auto specialization = ctx.get_specialization()) {
        sir::Specializer specializer{arena, specialization->params, specialization->args};
        args = specializer.specialize_expr_list(args);
    }

    if (auto func_def = specialize_expr.symbol.match<sir::FuncDef>()) {
        sir::FuncDef *constless_func_def = const_cast<sir::FuncDef *>(func_def);
        ssa::Function *ssa_func = ctx.ssa_funcs.find({constless_func_def, args});
        ssa::Value ssa_value = ssa::Value::from_func(ssa_func, ssa::Primitive::ADDR);
        return StoredValue::create_value(ssa_value);
    }

    ASSERT_UNREACHABLE;
}

StoredValue ExprSSAGenerator::generate_meta_field_expr(
    const sir::MetaFieldExpr &meta_field_expr,
    const StorageHints &hints
) {
    target::TargetDataLayout &data_layout = ctx.target->get_data_layout();

    sir::Expr sir_type = meta_field_expr.base.as<sir::MetaAccess>().expr;
    sir_type = ctx.resolve_if_generic(sir_type);

    if (meta_field_expr.field.value == "size") {
        ssa::Type ssa_type = TypeSSAGenerator{ctx}.generate(sir_type);
        unsigned size = data_layout.get_size(ssa_type);

        return StoredValue::create_value(ssa::Value::from_int_immediate(size, data_layout.get_usize_type()));
    } else if (meta_field_expr.field.value == "name") {
        std::string value = ReportText::to_string(sir_type);

        // TODO: Kind of a hack.
        sir::StringLiteral string_literal{
            .ast_node = nullptr,
            .type = meta_field_expr.type,
            .value = value,
        };

        return generate_string_literal(string_literal);
    } else if (meta_field_expr.field.value == "is_pointer") {
        unsigned value = sir_type.is<sir::PointerType>() ? 1 : 0;
        return StoredValue::create_value(ssa::Value::from_int_immediate(value, ssa::Primitive::U8));
    } else if (meta_field_expr.field.value == "is_static_array") {
        unsigned value = sir_type.is<sir::StaticArrayType>() ? 1 : 0;
        return StoredValue::create_value(ssa::Value::from_int_immediate(value, ssa::Primitive::U8));
    } else if (meta_field_expr.field.value == "is_tuple") {
        unsigned value = sir_type.is<sir::TupleExpr>() ? 1 : 0;
        return StoredValue::create_value(ssa::Value::from_int_immediate(value, ssa::Primitive::U8));
    } else if (meta_field_expr.field.value == "is_tuple") {
        unsigned value = sir_type.is<sir::TupleExpr>() ? 1 : 0;
        return StoredValue::create_value(ssa::Value::from_int_immediate(value, ssa::Primitive::U8));
    } else if (meta_field_expr.field.value == "is_struct") {
        unsigned value = sir_type.is_symbol<sir::StructDef>() ? 1 : 0;
        return StoredValue::create_value(ssa::Value::from_int_immediate(value, ssa::Primitive::U8));
    } else if (meta_field_expr.field.value == "is_enum") {
        unsigned value = sir_type.is_symbol<sir::EnumDef>() ? 1 : 0;
        return StoredValue::create_value(ssa::Value::from_int_immediate(value, ssa::Primitive::U8));
    } else if (meta_field_expr.field.value == "variants") {
        utils::Arena arena;
        std::span<sir::Expr> values;

        if (auto enum_def = sir_type.match_symbol<sir::EnumDef>()) {
            const sir::StaticArrayType &array_type = meta_field_expr.type.as<sir::StaticArrayType>();
            const sir::TupleExpr &tuple_type = array_type.base_type.as<sir::TupleExpr>();

            values = arena.allocate_array<sir::Expr>(enum_def->variants.size());

            for (unsigned i = 0; i < enum_def->variants.size(); i++) {
                sir::Expr name_expr = arena.create<sir::StringLiteral>(sir::StringLiteral{
                    .ast_node = nullptr,
                    .type = tuple_type.exprs[0],
                    .value = enum_def->variants[i]->ident.value,
                });

                sir::Expr value_expr = arena.create<sir::IntLiteral>(sir::IntLiteral{
                    .ast_node = nullptr,
                    .type = tuple_type.exprs[1],
                    .value = enum_def->variants[i]->value.as<sir::IntLiteral>().value,
                });

                values[i] = arena.create<sir::TupleExpr>(sir::TupleExpr{
                    .ast_node = nullptr,
                    .type = array_type.base_type,
                    .exprs = arena.create_array({name_expr, value_expr}),
                });
            }
        }

        sir::ArrayLiteral array_literal{
            .ast_node = nullptr,
            .type = meta_field_expr.type,
            .values = values,
        };

        return generate_array_literal(array_literal, hints);
    } else if (meta_field_expr.field.value == "num_variants") {
        unsigned num_variants;

        if (auto enum_def = sir_type.match_symbol<sir::EnumDef>()) {
            num_variants = enum_def->variants.size();
        } else {
            num_variants = 0;
        }

        return StoredValue::create_value(ssa::Value::from_int_immediate(num_variants, data_layout.get_usize_type()));
    } else {
        ASSERT_UNREACHABLE;
    }
}

StoredValue ExprSSAGenerator::generate_init_expr(const sir::InitExpr &init_expr, const StorageHints &hints) {
    sir::Ownership ownership = init_expr.resource->ownership;

    if (ownership == sir::Ownership::INIT_COND) {
        generate_deinit_flag_store(*init_expr.resource, DEINIT_FLAG_TRUE);
    }

    return generate(init_expr.value, hints);
}

StoredValue ExprSSAGenerator::generate_move_expr(const sir::MoveExpr &move_expr, const StorageHints &hints) {
    sir::Ownership ownership = move_expr.resource->ownership;

    if (ownership == sir::Ownership::MOVED_COND || ownership == sir::Ownership::INIT_COND) {
        generate_deinit_flag_store(*move_expr.resource, DEINIT_FLAG_FALSE);
    }

    return generate(move_expr.value, hints);
}

StoredValue ExprSSAGenerator::generate_deinit_expr(const sir::DeinitExpr &deinit_expr) {
    StoredValue ssa_val = generate_as_reference(deinit_expr.value);

    ctx.get_func_context().cur_deferred_deinits.push_back({
        .resource = &ctx.resolve_resource(*deinit_expr.resource),
        .ssa_ptr = ssa_val.get_ptr(),
    });

    return ssa_val;
}

StoredValue ExprSSAGenerator::generate_type_check(const sir::TypeCheckExpr &type_check_expr) {
    bool value = ctx.is_type_check_satisfied(type_check_expr);
    return StoredValue::create_value(ssa::Value::from_int_immediate(value, ssa::Primitive::U8));
}

StoredValue ExprSSAGenerator::generate_builtin_expr(const sir::BuiltinExpr &builtin_expr) {
    ssa::Builder builder{*ctx.get_ssa_func(), *ctx.get_ssa_block()};

    switch (builtin_expr.builtin) {
        case sir::Builtin::ATOMIC_LOAD: {
            StoredValue arg = generate(builtin_expr.args[0]).turn_into_value(ctx);
            ssa::Type type = TypeSSAGenerator{ctx}.generate(builtin_expr.type);
            ssa::Value value = ctx.append_atomic_load(type, arg.get_value());
            return StoredValue::create_value(value);
        }

        case sir::Builtin::ATOMIC_STORE: {
            StoredValue value = generate(builtin_expr.args[0]).turn_into_value(ctx);
            StoredValue dst = generate(builtin_expr.args[1]).turn_into_value(ctx);
            ctx.append_atomic_store(value.get_value(), dst.get_value());
            return StoredValue::create_value({});
        }

        case sir::Builtin::ATOMIC_SWAP: {
            StoredValue addr = generate(builtin_expr.args[0]).turn_into_value(ctx);
            StoredValue value = generate(builtin_expr.args[1]).turn_into_value(ctx);
            ssa::Value result = builder.emit_atomic_swap(addr.get_value(), value.get_value());
            return StoredValue::create_value(result);
        }

        case sir::Builtin::ATOMIC_CMPSWAP: {
            ssa::Value addr = generate(builtin_expr.args[0]).turn_into_value(ctx).get_value();
            ssa::Value current = generate(builtin_expr.args[1]).turn_into_value(ctx).get_value();
            ssa::Value new_ = generate(builtin_expr.args[2]).turn_into_value(ctx).get_value();
            ssa::Value success = generate(builtin_expr.args[3]).turn_into_value(ctx).get_value();

            ssa::Value result = builder.emit_atomic_cmpswap(addr, current, new_, success);
            return StoredValue::create_value(result);
        }

        case sir::Builtin::ATOMIC_ADD: {
            StoredValue addr = generate(builtin_expr.args[0]).turn_into_value(ctx);
            StoredValue value = generate(builtin_expr.args[1]).turn_into_value(ctx);
            ssa::Value result = builder.emit_atomic_add(addr.get_value(), value.get_value());
            return StoredValue::create_value(result);
        }

        case sir::Builtin::ATOMIC_SUB: {
            StoredValue addr = generate(builtin_expr.args[0]).turn_into_value(ctx);
            StoredValue value = generate(builtin_expr.args[1]).turn_into_value(ctx);
            ssa::Value result = builder.emit_atomic_sub(addr.get_value(), value.get_value());
            return StoredValue::create_value(result);
        }

        case sir::Builtin::ATOMIC_AND: {
            StoredValue addr = generate(builtin_expr.args[0]).turn_into_value(ctx);
            StoredValue value = generate(builtin_expr.args[1]).turn_into_value(ctx);
            ssa::Value result = builder.emit_atomic_and(addr.get_value(), value.get_value());
            return StoredValue::create_value(result);
        }

        case sir::Builtin::ATOMIC_OR: {
            StoredValue addr = generate(builtin_expr.args[0]).turn_into_value(ctx);
            StoredValue value = generate(builtin_expr.args[1]).turn_into_value(ctx);
            ssa::Value result = builder.emit_atomic_or(addr.get_value(), value.get_value());
            return StoredValue::create_value(result);
        }

        case sir::Builtin::ATOMIC_XOR: {
            StoredValue addr = generate(builtin_expr.args[0]).turn_into_value(ctx);
            StoredValue value = generate(builtin_expr.args[1]).turn_into_value(ctx);
            ssa::Value result = builder.emit_atomic_xor(addr.get_value(), value.get_value());
            return StoredValue::create_value(result);
        }

        case sir::Builtin::FRAME_ADDRESS: {
            ssa::VirtualRegister reg = ctx.next_vreg();
            ctx.get_ssa_block()->append({ssa::Opcode::FRAME_ADDRESS, reg, {}});
            ssa::Type type = ctx.target->get_data_layout().get_usize_type();
            return StoredValue::create_value(ssa::Value::from_register(reg, type));
        }
    }
}

StoredValue ExprSSAGenerator::generate_placeholder_expr(
    const sir::PlaceholderExpr &placeholder_expr,
    const StorageHints &hints
) {
    if (auto generic_method = std::get_if<sir::PlaceholderExpr::GenericMethod>(&placeholder_expr.kind)) {
        return generate_generic_method(*generic_method);
    } else if (auto binary_expr = std::get_if<sir::PlaceholderExpr::BinaryExpr>(&placeholder_expr.kind)) {
        return generate_generic_binary_expr(*binary_expr, placeholder_expr.type, hints);
    } else if (auto unary_expr = std::get_if<sir::PlaceholderExpr::UnaryExpr>(&placeholder_expr.kind)) {
        return generate_generic_unary_expr(*unary_expr, placeholder_expr.type, hints);
    } else {
        ASSERT_UNREACHABLE;
    }
}

StoredValue ExprSSAGenerator::generate_generic_method(const sir::PlaceholderExpr::GenericMethod &generic_method) {
    sir::Expr generic_arg = ctx.get_generic_arg(*generic_method.param);
    sir::Concrete<sir::StructDef> concrete_struct = generic_arg.as_concrete<sir::StructDef>();
    std::string_view method_name = generic_method.symbol_name;
    sir::Symbol method = concrete_struct.def->block.symbol_table->look_up(method_name);

    ssa::Function *ssa_func;

    if (auto func_def = method.match<sir::FuncDef>()) {
        ssa_func = ctx.ssa_funcs.find({func_def, concrete_struct.generic_args});
    } else if (auto default_method = method.match<sir::DefaultMethod>()) {
        ssa_func = ctx.ssa_impl_funcs.find({default_method, concrete_struct.generic_args});
    } else {
        ASSERT_UNREACHABLE;
    }

    ssa::Value ssa_value = ssa::Value::from_func(ssa_func, ssa::Primitive::ADDR);
    return StoredValue::create_value(ssa_value);
}

StoredValue ExprSSAGenerator::generate_generic_binary_expr(
    const sir::PlaceholderExpr::BinaryExpr &binary_expr,
    sir::Expr sir_type,
    const StorageHints &hints
) {
    sir::GenericParam &generic_param = binary_expr.lhs.get_type().as_symbol<sir::GenericParam>();
    sir::Expr generic_arg = ctx.get_generic_arg(generic_param);

    if (auto struct_def = generic_arg.match_symbol<sir::StructDef>()) {
        std::string_view method_name = sir::MagicMethods::look_up(binary_expr.op);
        sir::FuncDef &method = struct_def->block.symbol_table->look_up(method_name).as<sir::FuncDef>();

        sir::SymbolExpr callee{
            .ast_node = nullptr,
            .type = &method.type,
            .symbol = &method,
        };

        sir::PointerType lhs_type{
            .ast_node = nullptr,
            .base_type = binary_expr.lhs.get_type(),
        };

        sir::PointerType rhs_type{
            .ast_node = nullptr,
            .base_type = binary_expr.rhs.get_type(),
        };

        sir::UnaryExpr lhs{
            .ast_node = nullptr,
            .type = &lhs_type,
            .op = sir::UnaryOp::ADDR,
            .value = binary_expr.lhs,
        };

        sir::UnaryExpr rhs{
            .ast_node = nullptr,
            .type = &rhs_type,
            .op = sir::UnaryOp::ADDR,
            .value = binary_expr.rhs,
        };

        std::array<sir::Expr, 2> args{&lhs, &rhs};

        sir::CallExpr source_expr{
            .ast_node = nullptr,
            .type = sir_type,
            .callee = &callee,
            .args = args,
        };

        return generate_call_expr(source_expr, hints);
    } else {
        sir::BinaryExpr source_expr{
            .ast_node = nullptr,
            .type = sir_type,
            .op = binary_expr.op,
            .lhs = binary_expr.lhs,
            .rhs = binary_expr.rhs,
        };

        return generate_binary_expr(source_expr);
    }
}

StoredValue ExprSSAGenerator::generate_generic_unary_expr(
    const sir::PlaceholderExpr::UnaryExpr &unary_expr,
    sir::Expr sir_type,
    const StorageHints &hints
) {
    sir::GenericParam &generic_param = unary_expr.value.get_type().as_symbol<sir::GenericParam>();
    sir::Expr generic_arg = ctx.get_generic_arg(generic_param);

    if (auto struct_def = generic_arg.match_symbol<sir::StructDef>()) {
        std::string_view method_name = sir::MagicMethods::look_up(unary_expr.op);
        sir::FuncDef &method = struct_def->block.symbol_table->look_up(method_name).as<sir::FuncDef>();

        sir::SymbolExpr callee{
            .ast_node = nullptr,
            .type = &method.type,
            .symbol = &method,
        };

        sir::PointerType value_type{
            .ast_node = nullptr,
            .base_type = unary_expr.value.get_type(),
        };

        sir::UnaryExpr value{
            .ast_node = nullptr,
            .type = &value_type,
            .op = sir::UnaryOp::ADDR,
            .value = unary_expr.value,
        };

        std::array<sir::Expr, 1> args{&value};

        sir::CallExpr source_expr{
            .ast_node = nullptr,
            .type = sir_type,
            .callee = &callee,
            .args = args,
        };

        return generate_call_expr(source_expr, hints);
    } else {
        sir::UnaryExpr source_expr{
            .ast_node = nullptr,
            .type = sir_type,
            .op = unary_expr.op,
            .value = unary_expr.value,
        };

        return generate_unary_expr(source_expr);
    }
}

ssa::VirtualRegister ExprSSAGenerator::generate_pointer_expr(
    sir::BinaryOp op,
    ssa::Value ssa_lhs,
    ssa::Value ssa_rhs,
    ssa::Type ssa_base_type
) {
    if (op == sir::BinaryOp::ADD) {
        return ctx.append_offsetptr(std::move(ssa_lhs), std::move(ssa_rhs), ssa_base_type);
    } else if (op == sir::BinaryOp::SUB) {
        ssa::VirtualRegister ssa_neg_reg = ctx.next_vreg();
        ssa::Value ssa_zero = ssa::Value::from_int_immediate(0, ssa_rhs.get_type());
        ctx.get_ssa_block()->append(ssa::Instruction(ssa::Opcode::SUB, ssa_neg_reg, {ssa_zero, ssa_rhs}));

        ssa::Value ssa_neg_val = ssa::Value::from_register(ssa_neg_reg, ssa_rhs.get_type());
        return ctx.append_offsetptr(std::move(ssa_lhs), ssa_neg_val, ssa_base_type);
    } else {
        ASSERT_UNREACHABLE;
    }
}

StoredValue ExprSSAGenerator::generate_bool_expr(const sir::Expr &expr) {
    ssa::BasicBlockIter ssa_target_if_true = ctx.create_block();
    ssa::BasicBlockIter ssa_target_if_false = ctx.create_block();
    ssa::BasicBlockIter ssa_end = ctx.create_block();

    generate_branch(expr, {ssa_target_if_true, ssa_target_if_false});

    ssa::VirtualRegister ssa_slot_reg = ctx.append_alloca(ssa::Primitive::U8);
    ssa::Value ssa_slot = ssa::Value::from_register(ssa_slot_reg, ssa::Primitive::ADDR);

    ctx.append_block(ssa_target_if_true);
    ctx.append_store(ssa::Operand::from_int_immediate(1, ssa::Primitive::U8), ssa_slot);
    ctx.append_jmp(ssa_end);
    ctx.append_block(ssa_target_if_false);
    ctx.append_store(ssa::Operand::from_int_immediate(0, ssa::Primitive::U8), ssa_slot);
    ctx.append_jmp(ssa_end);
    ctx.append_block(ssa_end);

    return StoredValue::create_reference(ssa_slot, ssa::Primitive::U8);
}

void ExprSSAGenerator::generate_int_cmp_branch(
    const sir::BinaryExpr &binary_expr,
    ssa::Comparison ssa_cmp,
    CondBranchTargets targets
) {
    ssa::Value ssa_lhs = generate(binary_expr.lhs).turn_into_value(ctx).get_value();
    ssa::Value ssa_rhs = generate(binary_expr.rhs).turn_into_value(ctx).get_value();
    ctx.append_cjmp(ssa_lhs, ssa_cmp, ssa_rhs, targets.target_if_true, targets.target_if_false);
}

void ExprSSAGenerator::generate_fp_cmp_branch(
    const sir::BinaryExpr &binary_expr,
    ssa::Comparison ssa_cmp,
    CondBranchTargets targets
) {
    ssa::Value ssa_lhs = generate(binary_expr.lhs).turn_into_value(ctx).get_value();
    ssa::Value ssa_rhs = generate(binary_expr.rhs).turn_into_value(ctx).get_value();
    ctx.append_fcjmp(ssa_lhs, ssa_cmp, ssa_rhs, targets.target_if_true, targets.target_if_false);
}

void ExprSSAGenerator::generate_and_branch(const sir::BinaryExpr &binary_expr, CondBranchTargets targets) {
    ssa::BasicBlockIter ssa_rhs_block = ctx.create_block();
    generate_branch(binary_expr.lhs, {ssa_rhs_block, targets.target_if_false});
    ctx.append_block(ssa_rhs_block);
    generate_branch(binary_expr.rhs, {targets.target_if_true, targets.target_if_false});
}

void ExprSSAGenerator::generate_or_branch(const sir::BinaryExpr &binary_expr, CondBranchTargets targets) {
    ssa::BasicBlockIter ssa_rhs_block = ctx.create_block();
    generate_branch(binary_expr.lhs, {targets.target_if_true, ssa_rhs_block});
    ctx.append_block(ssa_rhs_block);
    generate_branch(binary_expr.rhs, {targets.target_if_true, targets.target_if_false});
}

void ExprSSAGenerator::generate_not_branch(const sir::UnaryExpr &unary_expr, CondBranchTargets targets) {
    generate_branch(unary_expr.value, {targets.target_if_false, targets.target_if_true});
}

void ExprSSAGenerator::generate_zero_check_branch(const sir::Expr &expr, CondBranchTargets targets) {
    ssa::Value ssa_value = generate(expr).turn_into_value(ctx).get_value();
    ssa::Comparison ssa_cmp = ssa::Comparison::NE;
    ssa::Value ssa_zero = ssa::Value::from_int_immediate(0, ssa_value.get_type());
    ctx.append_cjmp(ssa_value, ssa_cmp, ssa_zero, targets.target_if_true, targets.target_if_false);
}

void ExprSSAGenerator::generate_deinit_flag_store(const sir::Resource &resource, const ssa::Value &value) {
    const sir::Resource &resolved_resource = ctx.resolve_resource(resource);
    ssa::VirtualRegister deinit_flag = ctx.get_func_context().resource_deinit_flags.at(&resolved_resource);
    ctx.append_store(value, deinit_flag);

    for (const sir::Resource &sub_resource : resource.sub_resources) {
        generate_deinit_flag_store(sub_resource, value);
    }
}

ssa::Value ExprSSAGenerator::generate_field_access(
    const StoredValue &base,
    unsigned field_index,
    sir::Attributes::Layout type_layout
) {
    if (type_layout == sir::Attributes::Layout::DEFAULT) {
        ssa::VirtualRegister ssa_field_ptr_reg = ctx.append_memberptr(base.value_type, base.get_ptr(), field_index);
        return ssa::Value::from_register(ssa_field_ptr_reg, ssa::Primitive::ADDR);
    } else if (type_layout == sir::Attributes::Layout::OVERLAPPING) {
        return base.get_ptr();
    } else {
        ASSERT_UNREACHABLE;
    }
}

sir::Attributes::Layout ExprSSAGenerator::get_type_layout(const sir::Expr &type) {
    if (auto concrete_struct = type.match_concrete<sir::StructDef>()) {
        return concrete_struct->def->get_layout();
    } else {
        return sir::Attributes::Layout::DEFAULT;
    }
}

} // namespace banjo
