#include "sir_printer.hpp"

#include "banjo/sir/sir.hpp"
#include "banjo/sir/sir_match.hpp"
#include "banjo/utils/macros.hpp"

#include <sstream>

#define BEGIN_OBJECT(name)                                                                                             \
    stream << name << "\n";                                                                                            \
    indent++;

#define PRINT_FIELD_NAME(name) stream << get_indent() << name << ": ";

#define PRINT_FIELD(name, value)                                                                                       \
    PRINT_FIELD_NAME(name);                                                                                            \
    stream << (value) << "\n";

#define PRINT_EXPR_FIELD(name, value)                                                                                  \
    PRINT_FIELD_NAME(name);                                                                                            \
    print_expr(value);

#define PRINT_EXPR_LIST_FIELD(name, value)                                                                             \
    BEGIN_LIST_FIELD(name);                                                                                            \
                                                                                                                       \
    for (const Expr &expr : value) {                                                                                   \
        INDENT_LIST_ELEMENT();                                                                                         \
        print_expr(expr);                                                                                              \
    }                                                                                                                  \
                                                                                                                       \
    END_LIST();

#define PRINT_BLOCK_FIELD(name, value)                                                                                 \
    PRINT_FIELD_NAME(name);                                                                                            \
    print_block(value);

#define PRINT_META_BLOCK_FIELD(name, value)                                                                            \
    PRINT_FIELD_NAME(name);                                                                                            \
    print_meta_block(value);

#define BEGIN_LIST_FIELD(name)                                                                                         \
    PRINT_FIELD_NAME(name);                                                                                            \
    BEGIN_LIST();

#define BEGIN_LIST()                                                                                                   \
    stream << "\n";                                                                                                    \
    indent++

#define INDENT_LIST_ELEMENT() stream << get_indent();

#define END_LIST() indent--;

#define END_OBJECT() indent--;

namespace banjo::sir {

Printer::Printer(std::ostream &stream) : stream(stream) {}

void Printer::print(const Unit &unit) {
    BEGIN_OBJECT("Unit");
    BEGIN_LIST_FIELD("mods");

    for (const Module *mod : unit.mods) {
        if (mod->path != ModulePath{"main"}) {
            continue;
        }

        INDENT_LIST_ELEMENT();
        print_mod(*mod);
    }

    END_LIST();
}

void Printer::print_mod(const Module &mod) {
    BEGIN_OBJECT("Module");
    PRINT_FIELD_NAME("block");
    print_decl_block(mod.block);
    END_OBJECT();
}

void Printer::print_decl_block(const DeclBlock &decl_block) {
    stream << "\n";
    indent++;

    for (const Decl &decl : decl_block.decls) {
        stream << get_indent();
        print_decl(decl);
    }

    indent--;
}

void Printer::print_decl(const Decl &decl) {
    SIR_MATCH_DECL(
        decl,
        SIR_MATCH_IMPOSSIBLE,
        print_func_def(*inner),
        print_func_decl(*inner),
        print_native_func_decl(*inner),
        print_const_def(*inner),
        print_struct_def(*inner),
        print_struct_field(*inner),
        print_var_decl(*inner),
        print_native_var_decl(*inner),
        print_enum_def(*inner),
        print_enum_variant(*inner),
        print_union_def(*inner),
        print_union_case(*inner),
        print_proto_def(*inner),
        print_type_alias(*inner),
        print_use_decl(*inner),
        print_meta_if_stmt(*inner),
        print_expanded_meta_stmt(*inner),
        print_error(*inner)
    );
}

void Printer::print_func_def(const FuncDef &func_def) {
    BEGIN_OBJECT("FuncDef");
    PRINT_FIELD("ident", func_def.ident.value);
    PRINT_FIELD_NAME("type");
    print_func_type(func_def.type);
    PRINT_FIELD_NAME("block");
    print_block(func_def.block);

    if (func_def.attrs) {
        PRINT_FIELD_NAME("attrs");
        print_attrs(*func_def.attrs);
    }

    if (func_def.is_generic()) {
        PRINT_FIELD_NAME("generic_params")
        print_generic_params(func_def.generic_params);
    }

    END_OBJECT();
}

void Printer::print_func_decl(const FuncDecl &func_decl) {
    BEGIN_OBJECT("FuncDecl");
    PRINT_FIELD("ident", func_decl.ident.value);
    PRINT_FIELD_NAME("type");
    print_func_type(func_decl.type);

    if (func_decl.is_generic()) {
        PRINT_FIELD_NAME("generic_params")
        print_generic_params(func_decl.generic_params);
    }

    END_OBJECT();
}

void Printer::print_native_func_decl(const NativeFuncDecl &native_func_decl) {
    BEGIN_OBJECT("NativeFuncDecl");
    PRINT_FIELD("ident", native_func_decl.ident.value);
    PRINT_FIELD_NAME("type");
    print_func_type(native_func_decl.type);

    if (native_func_decl.attrs) {
        PRINT_FIELD_NAME("attrs");
        print_attrs(*native_func_decl.attrs);
    }

    END_OBJECT();
}

void Printer::print_const_def(const ConstDef &const_def) {
    BEGIN_OBJECT("ConstDef");
    PRINT_FIELD("ident", const_def.ident.value);
    PRINT_EXPR_FIELD("type", const_def.type);
    PRINT_EXPR_FIELD("value", const_def.value);
    END_OBJECT();
}

void Printer::print_struct_def(const StructDef &struct_def) {
    BEGIN_OBJECT("StructDef");
    PRINT_FIELD("ident", struct_def.ident.value);
    PRINT_FIELD_NAME("block");
    print_decl_block(struct_def.block);

    if (!struct_def.impls.empty()) {
        PRINT_EXPR_LIST_FIELD("impls", struct_def.impls);
    }

    if (struct_def.attrs) {
        PRINT_FIELD_NAME("attrs");
        print_attrs(*struct_def.attrs);
    }

    if (struct_def.is_generic()) {
        PRINT_FIELD_NAME("generic_params")
        print_generic_params(struct_def.generic_params);
    }

    END_OBJECT();
}

void Printer::print_struct_field(const StructField &struct_field) {
    BEGIN_OBJECT("StructField");
    PRINT_FIELD("ident", struct_field.ident.value);
    PRINT_EXPR_FIELD("type", struct_field.type);

    if (struct_field.attrs) {
        PRINT_FIELD_NAME("attrs");
        print_attrs(*struct_field.attrs);
    }

    END_OBJECT();
}

void Printer::print_var_decl(const VarDecl &var_decl) {
    BEGIN_OBJECT("VarDecl");
    PRINT_FIELD("ident", var_decl.ident.value);
    PRINT_EXPR_FIELD("type", var_decl.type);
    PRINT_EXPR_FIELD("value", var_decl.value);

    if (var_decl.attrs) {
        PRINT_FIELD_NAME("attrs");
        print_attrs(*var_decl.attrs);
    }

    END_OBJECT();
}

void Printer::print_native_var_decl(const NativeVarDecl &native_var_decl) {
    BEGIN_OBJECT("NativeVarDecl");
    PRINT_FIELD("ident", native_var_decl.ident.value);
    PRINT_EXPR_FIELD("type", native_var_decl.type);

    if (native_var_decl.attrs) {
        PRINT_FIELD_NAME("attrs");
        print_attrs(*native_var_decl.attrs);
    }

    END_OBJECT();
}

void Printer::print_enum_def(const EnumDef &enum_def) {
    BEGIN_OBJECT("EnumDef");
    PRINT_FIELD("ident", enum_def.ident.value);
    PRINT_FIELD_NAME("block");
    print_decl_block(enum_def.block);
    END_OBJECT();
}

void Printer::print_enum_variant(const EnumVariant &enum_variant) {
    BEGIN_OBJECT("EnumVariant");
    PRINT_FIELD("ident", enum_variant.ident.value);
    PRINT_EXPR_FIELD("value", enum_variant.value);
    END_OBJECT();
}

void Printer::print_union_def(const UnionDef &union_def) {
    BEGIN_OBJECT("UnionDef");
    PRINT_FIELD("ident", union_def.ident.value);
    PRINT_FIELD_NAME("block");
    print_decl_block(union_def.block);
    END_OBJECT();
}

void Printer::print_union_case(const UnionCase &union_case) {
    BEGIN_OBJECT("UnionCase");
    PRINT_FIELD("ident", union_case.ident.value);
    BEGIN_LIST_FIELD("fields");

    for (const UnionCaseField &field : union_case.fields) {
        INDENT_LIST_ELEMENT();
        BEGIN_OBJECT("UnionCaseField");
        PRINT_FIELD("ident", field.ident.value);
        PRINT_EXPR_FIELD("type", field.type);
        END_OBJECT();
    }

    END_LIST();
    END_OBJECT();
}

void Printer::print_proto_def(const ProtoDef &proto_def) {
    BEGIN_OBJECT("ProtoDef");
    PRINT_FIELD("ident", proto_def.ident.value);
    PRINT_FIELD_NAME("block");
    print_decl_block(proto_def.block);

    switch (proto_def.role) {
        case sir::ProtoDef::Role::NONE: break;
        case sir::ProtoDef::Role::COMPARE: PRINT_FIELD("role", "COMPARE"); break;
        case sir::ProtoDef::Role::ORDER: PRINT_FIELD("role", "ORDER"); break;
        case sir::ProtoDef::Role::ADD: PRINT_FIELD("role", "ADD"); break;
        case sir::ProtoDef::Role::SUB: PRINT_FIELD("role", "SUB"); break;
        case sir::ProtoDef::Role::MUL: PRINT_FIELD("role", "MUL"); break;
        case sir::ProtoDef::Role::DIV: PRINT_FIELD("role", "DIV"); break;
        case sir::ProtoDef::Role::MOD: PRINT_FIELD("role", "MOD"); break;
        case sir::ProtoDef::Role::BIT_AND: PRINT_FIELD("role", "BIT_AND"); break;
        case sir::ProtoDef::Role::BIT_OR: PRINT_FIELD("role", "BIT_OR"); break;
        case sir::ProtoDef::Role::BIT_XOR: PRINT_FIELD("role", "BIT_XOR"); break;
        case sir::ProtoDef::Role::SHL: PRINT_FIELD("role", "SHL"); break;
        case sir::ProtoDef::Role::SHR: PRINT_FIELD("role", "SHR"); break;
        case sir::ProtoDef::Role::AND: PRINT_FIELD("role", "AND"); break;
        case sir::ProtoDef::Role::OR: PRINT_FIELD("role", "OR"); break;
        case sir::ProtoDef::Role::NEG: PRINT_FIELD("role", "NEG"); break;
        case sir::ProtoDef::Role::BIT_NOT: PRINT_FIELD("role", "BIT_NOT"); break;
        case sir::ProtoDef::Role::COPY: PRINT_FIELD("role", "COPY"); break;
    }

    if (proto_def.is_generic()) {
        PRINT_FIELD_NAME("generic_params")
        print_generic_params(proto_def.generic_params);
    }

    END_OBJECT();
}

void Printer::print_type_alias(const TypeAlias &type_alias) {
    BEGIN_OBJECT("TypeAlias");
    PRINT_FIELD("ident", type_alias.ident.value);
    PRINT_EXPR_FIELD("type", type_alias.type);

    if (type_alias.is_generic()) {
        PRINT_FIELD_NAME("generic_params")
        print_generic_params(type_alias.generic_params);
    }

    END_OBJECT();
}

void Printer::print_use_decl(const UseDecl &use_decl) {
    BEGIN_OBJECT("UseDecl");
    PRINT_FIELD_NAME("root_item");
    print_use_item(use_decl.root_item);
    END_OBJECT();
}

void Printer::print_use_item(const UseItem &use_item) {
    if (auto use_ident = use_item.match<UseIdent>()) print_use_ident(*use_ident);
    else if (auto use_rebind = use_item.match<UseRebind>()) print_use_rebind(*use_rebind);
    else if (auto use_dot_expr = use_item.match<UseDotExpr>()) print_use_dot_expr(*use_dot_expr);
    else if (auto use_list = use_item.match<UseList>()) print_use_list(*use_list);
    else if (auto error = use_item.match<sir::Error>()) print_error(*error);
    else ASSERT_UNREACHABLE;
}

void Printer::print_use_ident(const UseIdent &use_ident) {
    BEGIN_OBJECT("UseIdent");
    PRINT_FIELD("value", use_ident.ident.value);
    END_OBJECT();
}

void Printer::print_use_rebind(const UseRebind &use_rebind) {
    BEGIN_OBJECT("UseRebind");
    PRINT_FIELD("target", use_rebind.target_ident.value);
    PRINT_FIELD("local", use_rebind.local_ident.value);
    END_OBJECT();
}

void Printer::print_use_dot_expr(const UseDotExpr &use_dot_expr) {
    BEGIN_OBJECT("UseDotExpr");
    PRINT_FIELD_NAME("lhs");
    print_use_item(use_dot_expr.lhs);
    PRINT_FIELD_NAME("rhs");
    print_use_item(use_dot_expr.rhs);
    END_OBJECT();
}

void Printer::print_use_list(const UseList &use_list) {
    BEGIN_OBJECT("UseList");
    BEGIN_LIST_FIELD("items");

    for (const UseItem &item : use_list.items) {
        INDENT_LIST_ELEMENT();
        print_use_item(item);
    }

    END_LIST();
    END_OBJECT();
}

void Printer::print_block(const Block &block) {
    stream << "\n";
    indent++;

    if (!block.resources.empty()) {
        BEGIN_LIST_FIELD("resources");

        for (const auto &[symbol, resource] : block.resources) {
            INDENT_LIST_ELEMENT();
            stream << "\"" << symbol.get_qualified_name() << "\": ";
            print_resource(resource, false);
        }

        END_LIST();
    }

    for (const Stmt &stmt : block.stmts) {
        stream << get_indent();
        print_stmt(stmt);
    }

    indent--;
}

void Printer::print_stmt(const Stmt &stmt) {
    SIR_MATCH_STMT(
        stmt,
        SIR_MATCH_IMPOSSIBLE,
        print_var_stmt(*inner),
        print_assign_stmt(*inner),
        print_comp_assign_stmt(*inner),
        print_switch_stmt(*inner),
        print_try_stmt(*inner),
        print_while_stmt(*inner),
        print_for_stmt(*inner),
        print_loop_stmt(*inner),
        print_continue_stmt(*inner),
        print_break_stmt(*inner),
        print_meta_if_stmt(*inner),
        print_meta_for_stmt(*inner),
        print_expanded_meta_stmt(*inner),
        print_expr_stmt(*inner),
        print_block_stmt(*inner),
        print_error(*inner)
    );
}

void Printer::print_var_stmt(const VarStmt &var_stmt) {
    BEGIN_OBJECT("VarStmt");
    PRINT_FIELD_NAME("local");
    print_local(var_stmt.local);
    PRINT_EXPR_FIELD("value", var_stmt.value);
    END_OBJECT();
}

void Printer::print_assign_stmt(const AssignStmt &assign_stmt) {
    BEGIN_OBJECT("AssignStmt");
    PRINT_EXPR_FIELD("lhs", assign_stmt.lhs);
    PRINT_EXPR_FIELD("rhs", assign_stmt.rhs);
    END_OBJECT();
}

void Printer::print_comp_assign_stmt(const CompAssignStmt &comp_assign_stmt) {
    BEGIN_OBJECT("CompAssignStmt");
    print_binary_op("op", comp_assign_stmt.op);
    PRINT_EXPR_FIELD("lhs", comp_assign_stmt.lhs);
    PRINT_EXPR_FIELD("rhs", comp_assign_stmt.rhs);
    END_OBJECT();
}

void Printer::print_switch_stmt(const SwitchStmt &switch_stmt) {
    BEGIN_OBJECT("SwitchStmt");
    PRINT_EXPR_FIELD("value", switch_stmt.value);
    BEGIN_LIST_FIELD("cond_branches");

    for (const SwitchCaseBranch &case_branch : switch_stmt.case_branches) {
        INDENT_LIST_ELEMENT();
        BEGIN_OBJECT("SwitchCaseBranch");
        PRINT_FIELD_NAME("local");
        print_local(case_branch.local);
        PRINT_BLOCK_FIELD("block", *case_branch.block);
        END_OBJECT();
    }

    END_LIST();
    END_OBJECT();
}

void Printer::print_try_stmt(const TryStmt &try_stmt) {
    BEGIN_OBJECT("TryStmt");
    PRINT_FIELD_NAME("success_branch");

    BEGIN_OBJECT("TrySuccessBranch");
    PRINT_FIELD("ident", try_stmt.success_branch.ident.value);
    PRINT_EXPR_FIELD("expr", try_stmt.success_branch.expr);
    PRINT_BLOCK_FIELD("block", *try_stmt.success_branch.block);
    END_OBJECT();

    PRINT_FIELD_NAME("except_branch");

    if (try_stmt.except_branch) {
        BEGIN_OBJECT("TryExceptBranch");
        PRINT_FIELD_NAME("local");
        print_local(try_stmt.except_branch->local);
        PRINT_BLOCK_FIELD("block", *try_stmt.except_branch->block);
        END_OBJECT();
    } else {
        stream << "none\n";
    }

    PRINT_FIELD_NAME("else_branch");

    if (try_stmt.else_branch) {
        BEGIN_OBJECT("TryElseBranch");
        PRINT_BLOCK_FIELD("block", *try_stmt.else_branch->block);
        END_OBJECT();
    } else {
        stream << "none\n";
    }

    END_OBJECT();
}

void Printer::print_while_stmt(const WhileStmt &while_stmt) {
    BEGIN_OBJECT("WhileStmt");
    PRINT_EXPR_FIELD("condition", while_stmt.condition);
    PRINT_BLOCK_FIELD("block", *while_stmt.block);
    END_OBJECT();
}

void Printer::print_for_stmt(const ForStmt &for_stmt) {
    BEGIN_OBJECT("ForStmt");

    switch (for_stmt.iter_kind) {
        case sir::IterKind::MOVE: PRINT_FIELD("iter_kind", "MOVE"); break;
        case sir::IterKind::REF: PRINT_FIELD("iter_kind", "REF"); break;
        case sir::IterKind::MUT: PRINT_FIELD("iter_kind", "MUT"); break;
    }

    PRINT_FIELD("ident", for_stmt.ident.value);
    PRINT_EXPR_FIELD("range", for_stmt.range);
    PRINT_BLOCK_FIELD("block", *for_stmt.block);
    END_OBJECT();
}

void Printer::print_loop_stmt(const LoopStmt &loop_stmt) {
    BEGIN_OBJECT("LoopStmt");
    PRINT_EXPR_FIELD("condition", loop_stmt.condition);
    PRINT_BLOCK_FIELD("block", *loop_stmt.block);

    if (loop_stmt.latch) {
        PRINT_BLOCK_FIELD("latch", *loop_stmt.latch);
    } else {
        PRINT_FIELD("latch", "none");
    }

    END_OBJECT();
}

void Printer::print_continue_stmt(const ContinueStmt & /*continue_stmt*/) {
    BEGIN_OBJECT("ContinueStmt");
    END_OBJECT();
}

void Printer::print_break_stmt(const BreakStmt & /*break_stmt*/) {
    BEGIN_OBJECT("BreakStmt");
    END_OBJECT();
}

void Printer::print_meta_if_stmt(const MetaIfStmt &meta_if_stmt) {
    BEGIN_OBJECT("MetaIfStmt");
    BEGIN_LIST_FIELD("cond_branches");

    for (const MetaIfCondBranch &cond_branch : meta_if_stmt.cond_branches) {
        INDENT_LIST_ELEMENT();
        BEGIN_OBJECT("MetaIfCondBranch");
        PRINT_EXPR_FIELD("condition", cond_branch.condition);
        PRINT_META_BLOCK_FIELD("block", cond_branch.block);
        END_OBJECT();
    }

    END_LIST();
    PRINT_FIELD_NAME("else_branch");

    if (meta_if_stmt.else_branch) {
        BEGIN_OBJECT("MetaIfElseBranch");
        PRINT_META_BLOCK_FIELD("block", meta_if_stmt.else_branch->block);
        END_OBJECT();
    } else {
        stream << "none\n";
    }

    END_OBJECT();
}

void Printer::print_meta_for_stmt(const MetaForStmt &meta_for_stmt) {
    BEGIN_OBJECT("MetaForStmt");
    PRINT_FIELD_NAME("local");
    print_local(meta_for_stmt.local);
    PRINT_EXPR_FIELD("range", meta_for_stmt.range);
    PRINT_META_BLOCK_FIELD("block", meta_for_stmt.block);
    END_OBJECT();
}

void Printer::print_expanded_meta_stmt(const ExpandedMetaStmt & /*expanded_meta_stmt*/) {
    BEGIN_OBJECT("ExpandedMetaStmt");
    END_OBJECT();
}

void Printer::print_expr_stmt(const Expr &expr) {
    BEGIN_OBJECT("Expr");
    PRINT_EXPR_FIELD("value", expr);
    END_OBJECT();
}

void Printer::print_block_stmt(const Block &block) {
    BEGIN_OBJECT("Block");
    PRINT_BLOCK_FIELD("block", block);
    END_OBJECT();
}

void Printer::print_expr(const Expr &expr) {
    SIR_MATCH_EXPR(
        expr,
        stream << "none\n",
        print_int_literal(*inner),
        print_fp_literal(*inner),
        print_bool_literal(*inner),
        print_char_literal(*inner),
        print_null_literal(*inner),
        print_none_literal(*inner),
        print_undefined_literal(*inner),
        print_array_literal(*inner),
        print_string_literal(*inner),
        print_struct_literal(*inner),
        print_union_case_literal(*inner),
        print_map_literal(*inner),
        print_closure_literal(*inner),
        print_symbol_expr(*inner),
        print_binary_expr(*inner),
        print_unary_expr(*inner),
        print_cast_expr(*inner),
        print_index_expr(*inner),
        print_call_expr(*inner),
        print_field_expr(*inner),
        print_range_expr(*inner),
        print_if_expr(*inner),
        print_return_expr(*inner),
        print_try_expr(*inner),
        print_tuple_expr(*inner),
        print_coercion_expr(*inner),
        print_specialize_expr(*inner),
        print_primitive_type(*inner),
        print_pointer_type(*inner),
        print_static_array_type(*inner),
        print_func_type(*inner),
        print_optional_type(*inner),
        print_result_type(*inner),
        print_array_type(*inner),
        print_map_type(*inner),
        print_closure_type(*inner),
        print_reference_type(*inner),
        print_never_type(*inner),
        print_ident_expr(*inner),
        print_star_expr(*inner),
        print_bracket_expr(*inner),
        print_dot_expr(*inner),
        print_pseudo_type(*inner),
        print_meta_access(*inner),
        print_meta_field_expr(*inner),
        print_meta_call_expr(*inner),
        print_init_expr(*inner),
        print_move_expr(*inner),
        print_deinit_expr(*inner),
        print_type_check_expr(*inner),
        print_builtin_expr(*inner),
        print_placeholder_expr(*inner),
        print_error(*inner)
    );
}

void Printer::print_int_literal(const IntLiteral &int_literal) {
    BEGIN_OBJECT("IntLiteral");
    PRINT_EXPR_FIELD("type", int_literal.type);
    PRINT_FIELD("value", int_literal.value);
    END_OBJECT();
}

void Printer::print_fp_literal(const FPLiteral &fp_literal) {
    BEGIN_OBJECT("FPLiteral");
    PRINT_EXPR_FIELD("type", fp_literal.type);
    PRINT_FIELD("value", fp_literal.value);
    END_OBJECT();
}

void Printer::print_bool_literal(const BoolLiteral &bool_literal) {
    BEGIN_OBJECT("BoolLiteral");
    PRINT_EXPR_FIELD("type", bool_literal.type);
    PRINT_FIELD("value", bool_literal.value ? "true" : "false");
    END_OBJECT();
}

void Printer::print_char_literal(const CharLiteral &char_literal) {
    BEGIN_OBJECT("CharLiteral");
    PRINT_EXPR_FIELD("type", char_literal.type);
    PRINT_FIELD("value", char_literal.value);
    END_OBJECT();
}

void Printer::print_null_literal(const NullLiteral &null_literal) {
    BEGIN_OBJECT("NullLiteral");
    PRINT_EXPR_FIELD("type", null_literal.type);
    END_OBJECT();
}

void Printer::print_none_literal(const NoneLiteral &none_literal) {
    BEGIN_OBJECT("NoneLiteral");
    PRINT_EXPR_FIELD("type", none_literal.type);
    END_OBJECT();
}

void Printer::print_undefined_literal(const UndefinedLiteral &undefined_literal) {
    BEGIN_OBJECT("UndefinedLiteral");
    PRINT_EXPR_FIELD("type", undefined_literal.type);
    END_OBJECT();
}

void Printer::print_array_literal(const ArrayLiteral &array_literal) {
    BEGIN_OBJECT("ArrayLiteral");
    PRINT_EXPR_FIELD("type", array_literal.type);
    PRINT_EXPR_LIST_FIELD("values", array_literal.values);
    END_OBJECT();
}

void Printer::print_string_literal(const StringLiteral &string_literal) {
    BEGIN_OBJECT("StringLiteral");
    PRINT_EXPR_FIELD("type", string_literal.type);
    PRINT_FIELD("value", string_literal.value);
    END_OBJECT();
}

void Printer::print_struct_literal(const StructLiteral &struct_literal) {
    BEGIN_OBJECT("StructLiteral");
    PRINT_EXPR_FIELD("type", struct_literal.type);
    BEGIN_LIST_FIELD("entries");

    for (const StructLiteralEntry &entry : struct_literal.entries) {
        INDENT_LIST_ELEMENT();
        BEGIN_OBJECT("StructLiteralEntry");
        PRINT_FIELD("field", entry.ident.value);
        PRINT_EXPR_FIELD("value", entry.value);
        END_OBJECT();
    }

    END_LIST();
    END_OBJECT();
}

void Printer::print_union_case_literal(const UnionCaseLiteral &union_case_literal) {
    BEGIN_OBJECT("UnionCaseLiteral");
    PRINT_EXPR_FIELD("type", union_case_literal.type);
    PRINT_EXPR_LIST_FIELD("args", union_case_literal.args);
    END_OBJECT();
}

void Printer::print_map_literal(const MapLiteral &map_literal) {
    BEGIN_OBJECT("MapLiteral");
    PRINT_EXPR_FIELD("type", map_literal.type);
    BEGIN_LIST_FIELD("entries");

    for (const MapLiteralEntry &entry : map_literal.entries) {
        INDENT_LIST_ELEMENT();
        BEGIN_OBJECT("MapLiteralEntry");
        PRINT_EXPR_FIELD("key", entry.key);
        PRINT_EXPR_FIELD("value", entry.value);
        END_OBJECT();
    }

    END_LIST();
    END_OBJECT();
}

void Printer::print_closure_literal(const ClosureLiteral &closure_literal) {
    BEGIN_OBJECT("ClosureLiteral");
    PRINT_EXPR_FIELD("type", closure_literal.type);
    PRINT_FIELD_NAME("func_type");
    print_func_type(closure_literal.func_type);
    PRINT_BLOCK_FIELD("block", *closure_literal.block);
    END_OBJECT();
}

void Printer::print_symbol_expr(const SymbolExpr &symbol_expr) {
    BEGIN_OBJECT("SymbolExpr");
    PRINT_EXPR_FIELD("type", symbol_expr.type);
    PRINT_FIELD("name", "\"" + symbol_expr.symbol.get_qualified_name() + "\"");
    END_OBJECT();
}

void Printer::print_binary_expr(const BinaryExpr &binary_expr) {
    BEGIN_OBJECT("BinaryExpr");
    PRINT_EXPR_FIELD("type", binary_expr.type);
    print_binary_op("op", binary_expr.op);
    PRINT_EXPR_FIELD("lhs", binary_expr.lhs);
    PRINT_EXPR_FIELD("rhs", binary_expr.rhs);
    END_OBJECT();
}

void Printer::print_unary_expr(const UnaryExpr &unary_expr) {
    BEGIN_OBJECT("UnaryExpr");
    print_unary_op("op", unary_expr.op);
    PRINT_EXPR_FIELD("type", unary_expr.type);
    PRINT_EXPR_FIELD("value", unary_expr.value);
    END_OBJECT();
}

void Printer::print_cast_expr(const CastExpr &cast_expr) {
    BEGIN_OBJECT("CastExpr");
    PRINT_EXPR_FIELD("type", cast_expr.type);
    PRINT_EXPR_FIELD("value", cast_expr.value);
    END_OBJECT();
}

void Printer::print_index_expr(const IndexExpr &index_expr) {
    BEGIN_OBJECT("IndexExpr");
    PRINT_EXPR_FIELD("type", index_expr.type);
    PRINT_EXPR_FIELD("base", index_expr.base);
    PRINT_EXPR_FIELD("index", index_expr.index);
    END_OBJECT();
}

void Printer::print_call_expr(const CallExpr &call_expr) {
    BEGIN_OBJECT("CallExpr");
    PRINT_EXPR_FIELD("type", call_expr.type);
    PRINT_EXPR_FIELD("callee", call_expr.callee);
    PRINT_EXPR_LIST_FIELD("args", call_expr.args);
    END_OBJECT();
}

void Printer::print_field_expr(const FieldExpr &field_expr) {
    BEGIN_OBJECT("FieldExpr");
    PRINT_EXPR_FIELD("type", field_expr.type);
    PRINT_EXPR_FIELD("base", field_expr.base);
    PRINT_FIELD("field", field_expr.field_index);
    END_OBJECT();
}

void Printer::print_range_expr(const RangeExpr &range_expr) {
    BEGIN_OBJECT("RangeExpr");
    PRINT_EXPR_FIELD("lhs", range_expr.lhs);
    PRINT_EXPR_FIELD("rhs", range_expr.rhs);
    END_OBJECT();
}

void Printer::print_if_expr(const IfExpr &if_expr) {
    BEGIN_OBJECT("IfStmt");
    PRINT_EXPR_FIELD("type", if_expr.type);
    BEGIN_LIST_FIELD("cond_branches");

    for (const IfCondBranch &cond_branch : if_expr.cond_branches) {
        INDENT_LIST_ELEMENT();
        BEGIN_OBJECT("IfCondBranch");
        PRINT_EXPR_FIELD("condition", cond_branch.condition);
        PRINT_BLOCK_FIELD("block", *cond_branch.block);
        END_OBJECT();
    }

    END_LIST();
    PRINT_FIELD_NAME("else_branch");

    if (if_expr.else_branch) {
        BEGIN_OBJECT("IfElseBranch");
        PRINT_BLOCK_FIELD("block", *if_expr.else_branch->block);
        END_OBJECT();
    } else {
        stream << "none\n";
    }

    END_OBJECT();
}

void Printer::print_return_expr(const ReturnExpr &return_expr) {
    BEGIN_OBJECT("ReturnExpr");
    PRINT_EXPR_FIELD("type", return_expr.type);
    PRINT_EXPR_FIELD("value", return_expr.value);
    END_OBJECT();
}

void Printer::print_try_expr(const TryExpr &try_expr) {
    BEGIN_OBJECT("TryExpr");
    PRINT_EXPR_FIELD("type", try_expr.type);
    PRINT_EXPR_FIELD("value", try_expr.value);
    PRINT_FIELD_NAME("except_branch");

    if (try_expr.except_branch) {
        BEGIN_OBJECT("TryExceptBranch");
        PRINT_FIELD_NAME("local");
        print_local(try_expr.except_branch->local);
        PRINT_BLOCK_FIELD("block", *try_expr.except_branch->block);
        END_OBJECT();
    } else {
        stream << "none\n";
    }
    PRINT_FIELD_NAME("else_branch");

    if (try_expr.else_branch) {
        BEGIN_OBJECT("TryElseBranch");
        PRINT_BLOCK_FIELD("block", *try_expr.else_branch->block);
        END_OBJECT();
    } else {
        stream << "none\n";
    }

    PRINT_EXPR_FIELD("return_type", try_expr.return_type);
    END_OBJECT();
}

void Printer::print_tuple_expr(const TupleExpr &tuple_expr) {
    BEGIN_OBJECT("TupleExpr");
    PRINT_EXPR_FIELD("type", tuple_expr.type);
    PRINT_EXPR_LIST_FIELD("exprs", tuple_expr.exprs);
    END_OBJECT();
}

void Printer::print_coercion_expr(const CoercionExpr &coercion_expr) {
    BEGIN_OBJECT("CoercionExpr");
    PRINT_EXPR_FIELD("type", coercion_expr.type);
    PRINT_EXPR_FIELD("value", coercion_expr.value);
    END_OBJECT();
}

void Printer::print_specialize_expr(const SpecializeExpr &specialize_expr) {
    BEGIN_OBJECT("SpecializeExpr");
    PRINT_EXPR_FIELD("type", specialize_expr.type);
    PRINT_FIELD("symbol", "\"" + specialize_expr.symbol.get_qualified_name() + "\"");
    PRINT_EXPR_LIST_FIELD("args", specialize_expr.args);
    END_OBJECT();
}

void Printer::print_primitive_type(const PrimitiveType &primitive_type) {
    BEGIN_OBJECT("PrimitiveType");

    switch (primitive_type.primitive) {
        case Primitive::I8: PRINT_FIELD("primitive", "I8"); break;
        case Primitive::I16: PRINT_FIELD("primitive", "I16"); break;
        case Primitive::I32: PRINT_FIELD("primitive", "I32"); break;
        case Primitive::I64: PRINT_FIELD("primitive", "I64"); break;
        case Primitive::U8: PRINT_FIELD("primitive", "U8"); break;
        case Primitive::U16: PRINT_FIELD("primitive", "U16"); break;
        case Primitive::U32: PRINT_FIELD("primitive", "U32"); break;
        case Primitive::U64: PRINT_FIELD("primitive", "U64"); break;
        case Primitive::USIZE: PRINT_FIELD("primitive", "USIZE"); break;
        case Primitive::F32: PRINT_FIELD("primitive", "F32"); break;
        case Primitive::F64: PRINT_FIELD("primitive", "F64"); break;
        case Primitive::BOOL: PRINT_FIELD("primitive", "BOOL"); break;
        case Primitive::CHAR: PRINT_FIELD("primitive", "CHAR"); break;
        case Primitive::ADDR: PRINT_FIELD("primitive", "ADDR"); break;
        case Primitive::VOID: PRINT_FIELD("primitive", "VOID"); break;
    }

    END_OBJECT();
}

void Printer::print_pointer_type(const PointerType &pointer_type) {
    BEGIN_OBJECT("PointerType");
    PRINT_EXPR_FIELD("base_type", pointer_type.base_type);
    END_OBJECT();
}

void Printer::print_static_array_type(const StaticArrayType &static_array_type) {
    BEGIN_OBJECT("StaticArrayType");
    PRINT_EXPR_FIELD("base_type", static_array_type.base_type);
    PRINT_EXPR_FIELD("length", static_array_type.length);
    END_OBJECT();
}

void Printer::print_func_type(const FuncType &func_type) {
    BEGIN_OBJECT("FuncType");
    BEGIN_LIST_FIELD("params");

    for (const Param &param : func_type.params) {
        INDENT_LIST_ELEMENT();
        BEGIN_OBJECT("Param");
        PRINT_FIELD("name", param.name.value);
        PRINT_EXPR_FIELD("type", param.type);

        if (param.attrs) {
            PRINT_FIELD_NAME("attrs");
            print_attrs(*param.attrs);
        }

        END_OBJECT();
    }

    END_LIST();
    PRINT_EXPR_FIELD("return_type", func_type.return_type);
    END_OBJECT();
}

void Printer::print_optional_type(const OptionalType &optional_type) {
    BEGIN_OBJECT("OptionalType");
    PRINT_EXPR_FIELD("base_type", optional_type.base_type);
    END_OBJECT();
}

void Printer::print_result_type(const ResultType &result_type) {
    BEGIN_OBJECT("ResultType");
    PRINT_EXPR_FIELD("value_type", result_type.value_type);
    PRINT_EXPR_FIELD("error_type", result_type.error_type);
    END_OBJECT();
}

void Printer::print_array_type(const ArrayType &array_type) {
    BEGIN_OBJECT("ArrayType");
    PRINT_EXPR_FIELD("base_type", array_type.base_type);
    END_OBJECT();
}

void Printer::print_map_type(const MapType &map_type) {
    BEGIN_OBJECT("MapType");
    PRINT_EXPR_FIELD("key_type", map_type.key_type);
    PRINT_EXPR_FIELD("value_type", map_type.value_type);
    END_OBJECT();
}

void Printer::print_closure_type(const ClosureType &closure_type) {
    BEGIN_OBJECT("ClosureType");
    PRINT_FIELD_NAME("type");
    print_func_type(closure_type.func_type);
    END_OBJECT();
}

void Printer::print_reference_type(const ReferenceType &reference_type) {
    BEGIN_OBJECT("ReferenceType");
    PRINT_FIELD("mut", reference_type.mut ? "true" : "false");
    PRINT_EXPR_FIELD("base_type", reference_type.base_type);
    END_OBJECT();
}

void Printer::print_never_type(const NeverType &) {
    BEGIN_OBJECT("NeverType");
    END_OBJECT();
}

void Printer::print_ident_expr(const IdentExpr &ident_expr) {
    BEGIN_OBJECT("IdentExpr");
    PRINT_FIELD("value", "\"" + std::string{ident_expr.value} + "\"");
    END_OBJECT();
}

void Printer::print_star_expr(const StarExpr &star_expr) {
    BEGIN_OBJECT("StarExpr");
    PRINT_EXPR_FIELD("value", star_expr.value);
    END_OBJECT();
}

void Printer::print_bracket_expr(const BracketExpr &bracket_expr) {
    BEGIN_OBJECT("BracketExpr");
    PRINT_EXPR_FIELD("lhs", bracket_expr.lhs);
    PRINT_EXPR_LIST_FIELD("rhs", bracket_expr.rhs);
    END_OBJECT();
}

void Printer::print_dot_expr(const DotExpr &dot_expr) {
    BEGIN_OBJECT("DotExpr");
    PRINT_EXPR_FIELD("lhs", dot_expr.lhs);
    PRINT_FIELD("rhs", dot_expr.rhs.value);
    END_OBJECT();
}

void Printer::print_pseudo_type(const PseudoType &pseudo_type) {
    BEGIN_OBJECT("PseudoType");

    switch (pseudo_type.kind) {
        case PseudoTypeKind::INT_LITERAL: PRINT_FIELD("kind", "INT_LITERAL"); break;
        case PseudoTypeKind::FP_LITERAL: PRINT_FIELD("kind", "FP_LITERAL"); break;
        case PseudoTypeKind::CHAR_LITERAL: PRINT_FIELD("kind", "CHAR_LITERAL"); break;
        case PseudoTypeKind::NULL_LITERAL: PRINT_FIELD("kind", "NULL_LITERAL"); break;
        case PseudoTypeKind::NONE_LITERAL: PRINT_FIELD("kind", "NONE_LITERAL"); break;
        case PseudoTypeKind::UNDEFINED_LITERAL: PRINT_FIELD("kind", "UNDEFINED_LITERAL"); break;
        case PseudoTypeKind::STRING_LITERAL: PRINT_FIELD("kind", "STRING_LITERAL"); break;
        case PseudoTypeKind::ARRAY_LITERAL: PRINT_FIELD("kind", "ARRAY_LITERAL"); break;
        case PseudoTypeKind::MAP_LITERAL: PRINT_FIELD("kind", "MAP_LITERAL"); break;
        case PseudoTypeKind::SELF_TYPE: PRINT_FIELD("kind", "SELF_TYPE"); break;
    }

    END_OBJECT();
}

void Printer::print_meta_access(const MetaAccess &meta_access) {
    BEGIN_OBJECT("MetaAccess");
    PRINT_EXPR_FIELD("expr", meta_access.expr);
    END_OBJECT();
}

void Printer::print_meta_field_expr(const MetaFieldExpr &meta_field_expr) {
    BEGIN_OBJECT("MetaFieldExpr");
    PRINT_EXPR_FIELD("type", meta_field_expr.type);
    PRINT_EXPR_FIELD("base", meta_field_expr.base);
    PRINT_FIELD("field", meta_field_expr.field.value);
    END_OBJECT();
}

void Printer::print_meta_call_expr(const MetaCallExpr &meta_call_expr) {
    BEGIN_OBJECT("MetaCallExpr");
    PRINT_EXPR_FIELD("type", meta_call_expr.type);
    PRINT_EXPR_FIELD("callee", meta_call_expr.callee);
    PRINT_EXPR_LIST_FIELD("args", meta_call_expr.args);
    END_OBJECT();
}

void Printer::print_init_expr(const InitExpr &init_expr) {
    BEGIN_OBJECT("InitExpr");
    PRINT_EXPR_FIELD("type", init_expr.type);
    PRINT_EXPR_FIELD("value", init_expr.value);
    END_OBJECT();
}

void Printer::print_move_expr(const MoveExpr &move_expr) {
    BEGIN_OBJECT("MoveExpr");
    PRINT_EXPR_FIELD("type", move_expr.type);
    PRINT_EXPR_FIELD("value", move_expr.value);
    END_OBJECT();
}

void Printer::print_deinit_expr(const DeinitExpr &deinit_expr) {
    BEGIN_OBJECT("DeinitExpr");
    PRINT_EXPR_FIELD("type", deinit_expr.type);
    PRINT_EXPR_FIELD("value", deinit_expr.value);
    PRINT_FIELD_NAME("resource");
    print_resource(*deinit_expr.resource, false);
    END_OBJECT();
}

void Printer::print_type_check_expr(const TypeCheckExpr &type_check_expr) {
    BEGIN_OBJECT("TypeCheckExpr");
    PRINT_EXPR_FIELD("type", type_check_expr.type);
    PRINT_EXPR_FIELD("type_to_check", type_check_expr.type_to_check);
    PRINT_EXPR_FIELD("constraint", type_check_expr.constraint);
    END_OBJECT();
}

void Printer::print_builtin_expr(const BuiltinExpr &builtin_expr) {
    BEGIN_OBJECT("BuiltinExpr");
    PRINT_EXPR_FIELD("type", builtin_expr.type);

    switch (builtin_expr.builtin) {
        case Builtin::ATOMIC_LOAD: PRINT_FIELD("builtin", "ATOMIC_LOAD"); break;
        case Builtin::ATOMIC_STORE: PRINT_FIELD("builtin", "ATOMIC_STORE"); break;
        case Builtin::ATOMIC_SWAP: PRINT_FIELD("builtin", "ATOMIC_SWAP"); break;
        case Builtin::ATOMIC_CMPSWAP: PRINT_FIELD("builtin", "ATOMIC_CMPSWAP"); break;
        case Builtin::ATOMIC_ADD: PRINT_FIELD("builtin", "ATOMIC_ADD"); break;
        case Builtin::ATOMIC_SUB: PRINT_FIELD("builtin", "ATOMIC_SUB"); break;
        case Builtin::ATOMIC_AND: PRINT_FIELD("builtin", "ATOMIC_AND"); break;
        case Builtin::ATOMIC_OR: PRINT_FIELD("builtin", "ATOMIC_OR"); break;
        case Builtin::ATOMIC_XOR: PRINT_FIELD("builtin", "ATOMIC_XOR"); break;
        case Builtin::FRAME_ADDRESS: PRINT_FIELD("builtin", "FRAME_ADDRESS"); break;
    }

    PRINT_EXPR_LIST_FIELD("args", builtin_expr.args);
    END_OBJECT();
}

void Printer::print_placeholder_expr(const PlaceholderExpr &placeholder_expr) {
    BEGIN_OBJECT("PlaceholderExpr");
    PRINT_EXPR_FIELD("type", placeholder_expr.type);
    PRINT_FIELD_NAME("kind");

    if (auto generic_method = std::get_if<PlaceholderExpr::GenericMethod>(&placeholder_expr.kind)) {
        BEGIN_OBJECT("GenericMethod");
        PRINT_FIELD("param", generic_method->param->ident.value);
        PRINT_FIELD("proto_def", generic_method->proto_def->ident.value);
        PRINT_FIELD("decl", generic_method->symbol_name);
        END_OBJECT();
    } else if (auto binary_expr = std::get_if<PlaceholderExpr::BinaryExpr>(&placeholder_expr.kind)) {
        BEGIN_OBJECT("BinaryExpr");
        print_binary_op("op", binary_expr->op);
        PRINT_EXPR_FIELD("lhs", binary_expr->lhs);
        PRINT_EXPR_FIELD("rhs", binary_expr->rhs);
        END_OBJECT();
    } else if (auto unary_expr = std::get_if<PlaceholderExpr::UnaryExpr>(&placeholder_expr.kind)) {
        BEGIN_OBJECT("UnaryExpr");
        print_unary_op("op", unary_expr->op);
        PRINT_EXPR_FIELD("value", unary_expr->value);
        END_OBJECT();
    } else {
        ASSERT_UNREACHABLE;
    }

    END_OBJECT();
}

void Printer::print_generic_params(std::span<GenericParam *> generic_params) {
    BEGIN_LIST();

    for (GenericParam *generic_param : generic_params) {
        INDENT_LIST_ELEMENT();
        BEGIN_OBJECT("GenericParam");
        PRINT_FIELD("ident", generic_param->ident.value);

        switch (generic_param->kind) {
            case GenericParamKind::TYPE: PRINT_FIELD("kind", "TYPE"); break;
            case GenericParamKind::SEQUENCE: PRINT_FIELD("kind", "SEQUENCE"); break;
        }

        PRINT_FIELD_NAME("constraint: ")
        BEGIN_OBJECT("TypeConstraint");

        switch (generic_param->constraint.kind) {
            case TypeConstraint::Kind::INTERSECTION: PRINT_FIELD("kind", "INTERSECTION"); break;
            case TypeConstraint::Kind::UNION: PRINT_FIELD("kind", "UNION"); break;
        }

        PRINT_EXPR_LIST_FIELD("components", generic_param->constraint.components);
        END_OBJECT();
        END_OBJECT();
    }

    END_LIST()
}

void Printer::print_local(const Local &local) {
    BEGIN_OBJECT("Local");
    PRINT_FIELD("name", local.name.value);
    PRINT_EXPR_FIELD("type", local.type);

    if (local.attrs) {
        PRINT_FIELD_NAME("attrs");
        print_attrs(*local.attrs);
    }

    END_OBJECT();
}

void Printer::print_attrs(const Attributes &attrs) {
    BEGIN_OBJECT("Attributes");
    PRINT_FIELD("exposed", attrs.exposed ? "true" : "false");
    PRINT_FIELD("dllexport", attrs.dllexport ? "true" : "false");
    PRINT_FIELD("test", attrs.test ? "true" : "false");

    if (attrs.link_name) {
        PRINT_FIELD("link_name", *attrs.link_name);
    }

    PRINT_FIELD("unmanaged", attrs.unmanaged ? "true" : "false");
    PRINT_FIELD("byval", attrs.byval ? "true" : "false");

    if (attrs.layout) {
        std::string value;

        switch (*attrs.layout) {
            case Attributes::Layout::DEFAULT: value = "default"; break;
            case Attributes::Layout::PACKED: value = "packed"; break;
            case Attributes::Layout::OVERLAPPING: value = "overlapping"; break;
            case Attributes::Layout::C: value = "c"; break;
        }

        PRINT_FIELD("layout", value);
    }

    PRINT_FIELD("c_variadic", attrs.c_variadic ? "true" : "false");
    PRINT_FIELD("never_inline", attrs.never_inline ? "true" : "false");

    END_OBJECT();
}

void Printer::print_binary_op(const char *field_name, BinaryOp op) {
    switch (op) {
        case BinaryOp::ADD: PRINT_FIELD(field_name, "ADD"); break;
        case BinaryOp::SUB: PRINT_FIELD(field_name, "SUB"); break;
        case BinaryOp::MUL: PRINT_FIELD(field_name, "MUL"); break;
        case BinaryOp::DIV: PRINT_FIELD(field_name, "DIV"); break;
        case BinaryOp::MOD: PRINT_FIELD(field_name, "MOD"); break;
        case BinaryOp::BIT_AND: PRINT_FIELD(field_name, "BIT_AND"); break;
        case BinaryOp::BIT_OR: PRINT_FIELD(field_name, "BIT_OR"); break;
        case BinaryOp::BIT_XOR: PRINT_FIELD(field_name, "BIT_XOR"); break;
        case BinaryOp::SHL: PRINT_FIELD(field_name, "SHL"); break;
        case BinaryOp::SHR: PRINT_FIELD(field_name, "SHR"); break;
        case BinaryOp::EQ: PRINT_FIELD(field_name, "EQ"); break;
        case BinaryOp::NE: PRINT_FIELD(field_name, "NE"); break;
        case BinaryOp::GT: PRINT_FIELD(field_name, "GT"); break;
        case BinaryOp::LT: PRINT_FIELD(field_name, "LT"); break;
        case BinaryOp::GE: PRINT_FIELD(field_name, "GE"); break;
        case BinaryOp::LE: PRINT_FIELD(field_name, "LE"); break;
        case BinaryOp::AND: PRINT_FIELD(field_name, "AND"); break;
        case BinaryOp::OR: PRINT_FIELD(field_name, "OR"); break;
    }
}

void Printer::print_unary_op(const char *field_name, UnaryOp op) {
    switch (op) {
        case UnaryOp::NEG: PRINT_FIELD(field_name, "NEG"); break;
        case UnaryOp::BIT_NOT: PRINT_FIELD(field_name, "BIT_NOT"); break;
        case UnaryOp::ADDR: PRINT_FIELD(field_name, "ADDR"); break;
        case UnaryOp::DEREF: PRINT_FIELD(field_name, "DEREF"); break;
        case UnaryOp::NOT: PRINT_FIELD(field_name, "NOT"); break;
        case UnaryOp::REF: PRINT_FIELD(field_name, "REF"); break;
        case UnaryOp::REF_MUT: PRINT_FIELD(field_name, "REF_MUT"); break;
        case UnaryOp::SHARE: PRINT_FIELD(field_name, "SHARE"); break;
    }
}

void Printer::print_meta_block(const MetaBlock &meta_block) {
    if (auto block = std::get_if<Block *>(&meta_block)) {
        print_block(**block);
    } else if (auto decl_block = std::get_if<DeclBlock *>(&meta_block)) {
        print_decl_block(**decl_block);
    } else {
        ASSERT_UNREACHABLE;
    }
}

void Printer::print_resource(const Resource &resource, bool is_sub_resource) {
    BEGIN_OBJECT("Resource");
    PRINT_EXPR_FIELD("type", resource.type);
    PRINT_FIELD("has_deinit", resource.has_deinit ? "true" : "false");

    switch (resource.ownership) {
        case Ownership::OWNED: PRINT_FIELD("ownership", "OWNED"); break;
        case Ownership::MOVED: PRINT_FIELD("ownership", "MOVED"); break;
        case Ownership::MOVED_COND: PRINT_FIELD("ownership", "MOVED_COND"); break;
        case Ownership::INIT_COND: PRINT_FIELD("ownership", "INIT_COND"); break;
    }

    if (is_sub_resource) {
        PRINT_FIELD("field_index", resource.field_index);
    }

    if (!resource.sub_resources.empty()) {
        BEGIN_LIST_FIELD("sub_resources");

        for (const Resource &sub_resource : resource.sub_resources) {
            INDENT_LIST_ELEMENT();
            print_resource(sub_resource, true);
        }

        END_LIST();
    }

    END_OBJECT();
}

void Printer::print_error(const Error & /* error */) {
    BEGIN_OBJECT("Error");
    END_OBJECT();
}

std::string Printer::get_indent() {
    return std::string(2 * indent, ' ');
}

std::string debugger_to_string(sir::Expr expr) {
    std::stringstream stream;
    sir::Printer{stream}.print_expr(expr);
    return stream.str();
}

} // namespace banjo::sir
