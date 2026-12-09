#include "sir_cloner.hpp"

#include "banjo/sir/sir_match.hpp"
#include "banjo/utils/macros.hpp"
#include "sir.hpp"

#include <variant>
#include <vector>

namespace banjo::sir {

Cloner::Cloner(Module &mod) : mod(mod) {}

Cloner::Cloner(Module &mod, SymbolTable &parent_symbol_table) : mod(mod) {
    push_symbol_table(&parent_symbol_table);
}

Cloner::Cloner(Module &mod, ExprHook expr_hook) : mod(mod), expr_hook(expr_hook) {}

DeclBlock Cloner::clone_decl_block(const DeclBlock &decl_block) {
    ASSERT(decl_block.symbol_table->symbols.empty());

    SymbolTable *symbol_table = push_symbol_table(decl_block.symbol_table->parent);

    std::vector<Decl> decls;
    decls.resize(decl_block.decls.size());

    for (unsigned i = 0; i < decl_block.decls.size(); i++) {
        decls[i] = clone_decl(decl_block.decls[i]);
    }

    pop_symbol_table();

    return DeclBlock{
        .ast_node = decl_block.ast_node,
        .decls = decls,
        .symbol_table = symbol_table,
    };
}

Decl Cloner::clone_decl(const Decl &decl) {
    SIR_MATCH_DECL(
        decl,
        return nullptr,
        return clone_func_def(*inner),
        return clone_func_decl(*inner),
        return clone_native_func_decl(*inner),
        return clone_const_def(*inner),
        return clone_struct_def(*inner),
        return clone_struct_field(*inner),
        return clone_var_decl(*inner),
        return clone_native_var_decl(*inner),
        return clone_enum_def(*inner),
        return clone_enum_variant(*inner),
        return clone_union_def(*inner),
        return clone_union_case(*inner),
        return clone_proto_def(*inner),
        return clone_type_alias(*inner),
        return clone_use_decl(*inner),
        return clone_meta_if_stmt(*inner),
        SIR_MATCH_IMPOSSIBLE,
        return clone_error(*inner)
    );
}

FuncDef *Cloner::clone_func_def(const FuncDef &func_def) {
    FuncDef *clone = mod.create(
        FuncDef{
            .ast_node = func_def.ast_node,
            .ident = clone_ident(func_def.ident),
            .parent = func_def.parent,
            .type = clone_func_type_directly(func_def.type),
            .block{},
            .attrs = clone_attrs(func_def.attrs),
            .generic_params = func_def.generic_params,
            .stage = SemaStage::NAME,
        }
    );

    for (unsigned i = 0; i < func_def.type.params.size(); i++) {
        symbol_map.emplace(&func_def.type.params[i], &clone->type.params[i]);
    }

    clone->block = clone_block(func_def.block);
    return clone;
}

FuncDecl *Cloner::clone_func_decl(const FuncDecl &func_decl) {
    return mod.create(
        FuncDecl{
            .ast_node = func_decl.ast_node,
            .ident = clone_ident(func_decl.ident),
            .type = clone_func_type_directly(func_decl.type),
            .generic_params = func_decl.generic_params,
            .stage = SemaStage::NAME,
        }
    );
}

NativeFuncDecl *Cloner::clone_native_func_decl(const NativeFuncDecl &native_func_decl) {
    return mod.create(
        NativeFuncDecl{
            .ast_node = native_func_decl.ast_node,
            .ident = clone_ident(native_func_decl.ident),
            .type = clone_func_type_directly(native_func_decl.type),
            .attrs = clone_attrs(native_func_decl.attrs),
            .stage = SemaStage::NAME,
        }
    );
}

ConstDef *Cloner::clone_const_def(const ConstDef &const_def) {
    return mod.create(
        ConstDef{
            .ast_node = const_def.ast_node,
            .ident = clone_ident(const_def.ident),
            .type = clone_expr(const_def.type),
            .value = clone_expr(const_def.value),
            .stage = SemaStage::NAME,
        }
    );
}

StructDef *Cloner::clone_struct_def(const StructDef &struct_def) {
    ASSERT(struct_def.fields.empty());

    return mod.create(
        StructDef{
            .ast_node = struct_def.ast_node,
            .ident = clone_ident(struct_def.ident),
            .block = clone_decl_block(struct_def.block),
            .role = struct_def.role,
            .fields = {},
            .impls = clone_expr_list(struct_def.impls),
            .attrs = clone_attrs(struct_def.attrs),
            .generic_params = struct_def.generic_params,
            .stage = SemaStage::NAME,
        }
    );
}

StructField *Cloner::clone_struct_field(const StructField & /*struct_field*/) {
    ASSERT_UNREACHABLE;
}

VarDecl *Cloner::clone_var_decl(const VarDecl &var_decl) {
    return mod.create(
        VarDecl{
            .ast_node = var_decl.ast_node,
            .ident = clone_ident(var_decl.ident),
            .type = clone_expr(var_decl.type),
            .value = clone_expr(var_decl.value),
            .attrs = clone_attrs(var_decl.attrs),
            .stage = SemaStage::NAME,
        }
    );
}

NativeVarDecl *Cloner::clone_native_var_decl(const NativeVarDecl &native_var_decl) {
    return mod.create(
        NativeVarDecl{
            .ast_node = native_var_decl.ast_node,
            .ident = clone_ident(native_var_decl.ident),
            .type = clone_expr(native_var_decl.type),
            .attrs = clone_attrs(native_var_decl.attrs),
            .stage = SemaStage::NAME,
        }
    );
}

EnumDef *Cloner::clone_enum_def(const EnumDef &enum_def) {
    ASSERT(enum_def.variants.empty());

    return mod.create(
        EnumDef{
            .ast_node = enum_def.ast_node,
            .ident = clone_ident(enum_def.ident),
            .block = enum_def.block,
            .variants = {},
            .stage = SemaStage::NAME,
        }
    );
}

EnumVariant *Cloner::clone_enum_variant(const EnumVariant &enum_variant) {
    return mod.create(
        EnumVariant{
            .ast_node = enum_variant.ast_node,
            .ident = clone_ident(enum_variant.ident),
            .type = clone_expr(enum_variant.type),
            .value = clone_expr(enum_variant.value),
            .stage = SemaStage::NAME,
        }
    );
}

UnionDef *Cloner::clone_union_def(const UnionDef &union_def) {
    return mod.create(
        UnionDef{
            .ast_node = union_def.ast_node,
            .ident = clone_ident(union_def.ident),
            .block = clone_decl_block(union_def.block),
            .cases = {},
            .stage = SemaStage::NAME,
        }
    );
}

UnionCase *Cloner::clone_union_case(const UnionCase &union_case) {
    return mod.create(
        UnionCase{
            .ast_node = union_case.ast_node,
            .ident = clone_ident(union_case.ident),
            .fields = union_case.fields,
            .stage = SemaStage::NAME,
        }
    );
}

ProtoDef *Cloner::clone_proto_def(const ProtoDef &proto_def) {
    return mod.create(
        ProtoDef{
            .ast_node = proto_def.ast_node,
            .ident = clone_ident(proto_def.ident),
            .block = clone_decl_block(proto_def.block),
            .role = proto_def.role,
            .func_decls = {},
            .generic_params = proto_def.generic_params,
            .stage = SemaStage::NAME,
        }
    );
}

TypeAlias *Cloner::clone_type_alias(const TypeAlias &type_alias) {
    return mod.create(
        TypeAlias{
            .ast_node = type_alias.ast_node,
            .ident = clone_ident(type_alias.ident),
            .type = clone_expr(type_alias.type),
            .generic_params = type_alias.generic_params,
            .symbol_table = type_alias.symbol_table,
            .stage = SemaStage::NAME,
        }
    );
}

UseDecl *Cloner::clone_use_decl(const UseDecl &use_decl) {
    return mod.create(
        UseDecl{
            .ast_node = use_decl.ast_node,
            .root_item = clone_use_item(use_decl.root_item),
        }
    );
}

MetaIfStmt *Cloner::clone_meta_if_stmt(const MetaIfStmt &meta_if_stmt) {
    std::span<MetaIfCondBranch> cond_branches = mod.allocate_array<MetaIfCondBranch>(meta_if_stmt.cond_branches.size());

    for (unsigned i = 0; i < meta_if_stmt.cond_branches.size(); i++) {
        const MetaIfCondBranch &if_cond_branch = meta_if_stmt.cond_branches[i];

        cond_branches[i] = MetaIfCondBranch{
            .ast_node = if_cond_branch.ast_node,
            .condition = clone_expr(if_cond_branch.condition),
            .block = clone_meta_block(if_cond_branch.block),
        };
    }

    std::optional<MetaIfElseBranch> else_branch;

    if (meta_if_stmt.else_branch) {
        else_branch = MetaIfElseBranch{
            .ast_node = meta_if_stmt.else_branch->ast_node,
            .block = clone_meta_block(meta_if_stmt.else_branch->block),
        };
    }

    return mod.create(
        MetaIfStmt{
            .ast_node = meta_if_stmt.ast_node,
            .cond_branches = cond_branches,
            .else_branch = else_branch,
        }
    );
}

MetaForStmt *Cloner::clone_meta_for_stmt(const MetaForStmt &meta_for_stmt) {
    return mod.create(
        MetaForStmt{
            .ast_node = meta_for_stmt.ast_node,
            .local = clone_local(meta_for_stmt.local),
            .range = clone_expr(meta_for_stmt.range),
            .block = clone_meta_block(meta_for_stmt.block),
            .generic_param = nullptr,
        }
    );
}

UseItem Cloner::clone_use_item(const UseItem &use_item) {
    if (auto use_ident = use_item.match<UseIdent>()) return clone_use_ident(*use_ident);
    else if (auto use_rebind = use_item.match<UseRebind>()) return clone_use_rebind(*use_rebind);
    else if (auto use_dot_expr = use_item.match<UseDotExpr>()) return clone_use_dot_expr(*use_dot_expr);
    else if (auto use_list = use_item.match<UseList>()) return clone_use_list(*use_list);
    else if (auto error = use_item.match<Error>()) return clone_error(*error);
    else ASSERT_UNREACHABLE;
}

UseIdent *Cloner::clone_use_ident(const UseIdent &use_ident) {
    return mod.create(
        UseIdent{
            .ident = clone_ident(use_ident.ident),
            .symbol = nullptr,
            .stage = SemaStage::NAME,
        }
    );
}

UseRebind *Cloner::clone_use_rebind(const UseRebind &use_rebind) {
    return mod.create(
        UseRebind{
            .ast_node = use_rebind.ast_node,
            .target_ident = clone_ident(use_rebind.target_ident),
            .local_ident = clone_ident(use_rebind.local_ident),
            .symbol = nullptr,
            .stage = SemaStage::NAME,
        }
    );
}

UseDotExpr *Cloner::clone_use_dot_expr(const UseDotExpr &use_dot_expr) {
    return mod.create(
        UseDotExpr{
            .ast_node = use_dot_expr.ast_node,
            .lhs = clone_use_item(use_dot_expr.lhs),
            .rhs = clone_use_item(use_dot_expr.rhs),
        }
    );
}

UseList *Cloner::clone_use_list(const UseList &use_list) {
    std::span<UseItem> items = mod.allocate_array<UseItem>(use_list.items.size());

    for (unsigned i = 0; i < use_list.items.size(); i++) {
        items[i] = clone_use_item(use_list.items[i]);
    }

    return mod.create(
        UseList{
            .ast_node = use_list.ast_node,
            .items = items,
        }
    );
}

Block Cloner::clone_block(const Block &block) {
    // ASSERT(block.symbol_table->symbols.empty());

    SymbolTable *symbol_table = push_symbol_table(block.symbol_table->parent);
    std::vector<Stmt> stmts(block.stmts.size());

    for (unsigned i = 0; i < block.stmts.size(); i++) {
        stmts[i] = clone_stmt(block.stmts[i]);
    }

    for (auto [name, symbol] : block.symbol_table->symbols) {
        symbol_table->symbols.emplace(name, resolve_symbol(symbol));
    }

    for (Symbol symbol : block.symbol_table->local_symbols_ordered) {
        symbol_table->local_symbols_ordered.push_back(resolve_symbol(symbol));
    }

    pop_symbol_table();

    return Block{
        .ast_node = block.ast_node,
        .stmts = stmts,
        .symbol_table = symbol_table,
    };
}

Stmt Cloner::clone_stmt(const Stmt &stmt) {
    SIR_MATCH_STMT(
        stmt,
        return nullptr,
        return clone_var_stmt(*inner),
        return clone_assign_stmt(*inner),
        return clone_comp_assign_stmt(*inner),
        return clone_switch_stmt(*inner),
        return clone_try_stmt(*inner),
        return clone_while_stmt(*inner),
        return clone_for_stmt(*inner),
        return clone_loop_stmt(*inner),
        return clone_continue_stmt(*inner),
        return clone_break_stmt(*inner),
        return clone_meta_if_stmt(*inner),
        return clone_meta_for_stmt(*inner),
        SIR_MATCH_IMPOSSIBLE,
        return clone_expr_stmt(*inner),
        return clone_block_stmt(*inner),
        return clone_error(*inner)
    );
}

VarStmt *Cloner::clone_var_stmt(const VarStmt &var_stmt) {
    VarStmt *clone = mod.create(
        VarStmt{
            .ast_node = var_stmt.ast_node,
            .local = clone_local(var_stmt.local),
            .value = clone_expr(var_stmt.value),
        }
    );

    symbol_map.emplace(const_cast<Local *>(&var_stmt.local), &clone->local);
    return clone;
}

AssignStmt *Cloner::clone_assign_stmt(const AssignStmt &assign_stmt) {
    return mod.create(
        AssignStmt{
            .ast_node = assign_stmt.ast_node,
            .lhs = clone_expr(assign_stmt.lhs),
            .rhs = clone_expr(assign_stmt.rhs),
        }
    );
}

CompAssignStmt *Cloner::clone_comp_assign_stmt(const CompAssignStmt &comp_assign_stmt) {
    return mod.create(
        CompAssignStmt{
            .ast_node = comp_assign_stmt.ast_node,
            .op = comp_assign_stmt.op,
            .lhs = clone_expr(comp_assign_stmt.lhs),
            .rhs = clone_expr(comp_assign_stmt.rhs),
        }
    );
}

SwitchStmt *Cloner::clone_switch_stmt(const SwitchStmt &switch_stmt) {
    std::span<SwitchCaseBranch> case_branches = mod.allocate_array<SwitchCaseBranch>(switch_stmt.case_branches.size());

    for (unsigned i = 0; i < switch_stmt.case_branches.size(); i++) {
        const SwitchCaseBranch &switch_cond_branch = switch_stmt.case_branches[i];

        case_branches[i] = SwitchCaseBranch{
            .ast_node = switch_cond_branch.ast_node,
            .local = clone_local(switch_cond_branch.local),
            .block = mod.create(clone_block(*switch_cond_branch.block)),
        };
    }

    return mod.create(
        SwitchStmt{
            .ast_node = switch_stmt.ast_node,
            .value = clone_expr(switch_stmt.value),
            .case_branches = case_branches,
        }
    );
}

TryStmt *Cloner::clone_try_stmt(const TryStmt &try_stmt) {
    TrySuccessBranch success_branch{
        .ast_node = try_stmt.success_branch.ast_node,
        .ident = clone_ident(try_stmt.success_branch.ident),
        .expr = clone_expr(try_stmt.success_branch.expr),
        .block = mod.create(clone_block(*try_stmt.success_branch.block)),
    };

    std::optional<TryExceptBranch> except_branch;

    if (try_stmt.except_branch) {
        except_branch = TryExceptBranch{
            .ast_node = try_stmt.except_branch->ast_node,
            .local = clone_local(try_stmt.except_branch->local),
            .block = mod.create(clone_block(*try_stmt.except_branch->block)),
        };
    }

    std::optional<TryElseBranch> else_branch;

    if (try_stmt.else_branch) {
        else_branch = TryElseBranch{
            .ast_node = try_stmt.else_branch->ast_node,
            .block = mod.create(clone_block(*try_stmt.else_branch->block)),
        };
    }

    return mod.create(
        TryStmt{
            .ast_node = try_stmt.ast_node,
            .success_branch = success_branch,
            .except_branch = except_branch,
            .else_branch = else_branch,
        }
    );
}

WhileStmt *Cloner::clone_while_stmt(const WhileStmt &while_stmt) {
    return mod.create(
        WhileStmt{
            .ast_node = while_stmt.ast_node,
            .condition = clone_expr(while_stmt.condition),
            .block = mod.create(clone_block(*while_stmt.block)),
        }
    );
}

ForStmt *Cloner::clone_for_stmt(const ForStmt &for_stmt) {
    return mod.create(
        ForStmt{
            .ast_node = for_stmt.ast_node,
            .iter_kind = for_stmt.iter_kind,
            .ident = clone_ident(for_stmt.ident),
            .range = clone_expr(for_stmt.range),
            .block = mod.create(clone_block(*for_stmt.block)),
        }
    );
}

LoopStmt *Cloner::clone_loop_stmt(const LoopStmt &loop_stmt) {
    return mod.create(
        sir::LoopStmt{
            .ast_node = loop_stmt.ast_node,
            .condition = clone_expr(loop_stmt.condition),
            .block = mod.create(clone_block(*loop_stmt.block)),
            .latch = mod.create(clone_block(*loop_stmt.latch)),
        }
    );
}

ContinueStmt *Cloner::clone_continue_stmt(const ContinueStmt &continue_stmt) {
    return mod.create(
        ContinueStmt{
            .ast_node = continue_stmt.ast_node,
        }
    );
}

BreakStmt *Cloner::clone_break_stmt(const BreakStmt &break_stmt) {
    return mod.create(
        BreakStmt{
            .ast_node = break_stmt.ast_node,
        }
    );
}

Expr *Cloner::clone_expr_stmt(const Expr &expr) {
    return mod.create(clone_expr(expr));
}

Block *Cloner::clone_block_stmt(const Block &block) {
    return mod.create(clone_block(block));
}

Expr Cloner::clone_expr(const Expr &expr) {
    if (expr_hook) {
        Expr clone = (*expr_hook)(expr);

        if (clone) {
            return clone;
        }
    }

    SIR_MATCH_EXPR(
        expr,
        return nullptr,
        return clone_int_literal(*inner),
        return clone_fp_literal(*inner),
        return clone_bool_literal(*inner),
        return clone_char_literal(*inner),
        return clone_null_literal(*inner),
        return clone_none_literal(*inner),
        return clone_undefined_literal(*inner),
        return clone_array_literal(*inner),
        return clone_string_literal(*inner),
        return clone_struct_literal(*inner),
        return clone_union_case_literal(*inner),
        return clone_map_literal(*inner),
        return clone_closure_literal(*inner),
        return clone_symbol_expr(*inner),
        return clone_binary_expr(*inner),
        return clone_unary_expr(*inner),
        return clone_cast_expr(*inner),
        return clone_index_expr(*inner),
        return clone_call_expr(*inner),
        return clone_field_expr(*inner),
        return clone_range_expr(*inner),
        return clone_if_expr(*inner),
        return clone_return_expr(*inner),
        return clone_try_expr(*inner),
        return clone_tuple_expr(*inner),
        return clone_coercion_expr(*inner),
        return clone_specialize_expr(*inner),
        return clone_primitive_type(*inner),
        return clone_pointer_type(*inner),
        return clone_static_array_type(*inner),
        return clone_func_type(*inner),
        return clone_optional_type(*inner),
        return clone_result_type(*inner),
        return clone_array_type(*inner),
        return clone_map_type(*inner),
        return clone_closure_type(*inner),
        return clone_reference_type(*inner),
        return clone_never_type(*inner),
        return clone_ident_expr(*inner),
        return clone_star_expr(*inner),
        return clone_bracket_expr(*inner),
        return clone_dot_expr(*inner),
        return clone_pseudo_type(*inner),
        return clone_meta_access(*inner),
        return clone_meta_field_expr(*inner),
        return clone_meta_call_expr(*inner),
        return clone_init_expr(*inner),
        return clone_move_expr(*inner),
        return clone_deinit_expr(*inner),
        return clone_type_check_expr(*inner),
        return clone_builtin_expr(*inner),
        return clone_placeholder_expr(*inner),
        return clone_error(*inner)
    );
}

std::vector<Expr> Cloner::clone_expr_list(const std::vector<Expr> &exprs) {
    std::vector<Expr> clone(exprs.size());

    for (unsigned i = 0; i < exprs.size(); i++) {
        clone[i] = clone_expr(exprs[i]);
    }

    return clone;
}

std::span<Expr> Cloner::clone_expr_span(std::span<Expr> exprs) {
    std::span<Expr> clone = mod.allocate_array<Expr>(exprs.size());

    for (unsigned i = 0; i < exprs.size(); i++) {
        clone[i] = clone_expr(exprs[i]);
    }

    return clone;
}

IntLiteral *Cloner::clone_int_literal(const IntLiteral &int_literal) {
    return mod.create(
        IntLiteral{
            .ast_node = int_literal.ast_node,
            .type = clone_expr(int_literal.type),
            .value = int_literal.value,
        }
    );
}

FPLiteral *Cloner::clone_fp_literal(const FPLiteral &fp_literal) {
    return mod.create(
        FPLiteral{
            .ast_node = fp_literal.ast_node,
            .type = clone_expr(fp_literal.type),
            .value = fp_literal.value,
        }
    );
}

BoolLiteral *Cloner::clone_bool_literal(const BoolLiteral &bool_literal) {
    return mod.create(
        BoolLiteral{
            .ast_node = bool_literal.ast_node,
            .type = clone_expr(bool_literal.type),
            .value = bool_literal.value,
        }
    );
}

CharLiteral *Cloner::clone_char_literal(const CharLiteral &char_literal) {
    return mod.create(
        CharLiteral{
            .ast_node = char_literal.ast_node,
            .type = clone_expr(char_literal.type),
            .value = char_literal.value,
        }
    );
}

NullLiteral *Cloner::clone_null_literal(const NullLiteral &null_literal) {
    return mod.create(
        NullLiteral{
            .ast_node = null_literal.ast_node,
            .type = clone_expr(null_literal.type),
        }
    );
}

NoneLiteral *Cloner::clone_none_literal(const NoneLiteral &none_literal) {
    return mod.create(
        NoneLiteral{
            .ast_node = none_literal.ast_node,
            .type = clone_expr(none_literal.type),
        }
    );
}

UndefinedLiteral *Cloner::clone_undefined_literal(const UndefinedLiteral &undefined_literal) {
    return mod.create(
        UndefinedLiteral{
            .ast_node = undefined_literal.ast_node,
            .type = clone_expr(undefined_literal.type),
        }
    );
}

ArrayLiteral *Cloner::clone_array_literal(const ArrayLiteral &array_literal) {
    return mod.create(
        ArrayLiteral{
            .ast_node = array_literal.ast_node,
            .type = clone_expr(array_literal.type),
            .values = clone_expr_span(array_literal.values),
        }
    );
}

StringLiteral *Cloner::clone_string_literal(const StringLiteral &string_literal) {
    return mod.create(
        StringLiteral{
            .ast_node = string_literal.ast_node,
            .type = clone_expr(string_literal.type),
            .value = mod.create_string(string_literal.value),
        }
    );
}

StructLiteral *Cloner::clone_struct_literal(const StructLiteral &struct_literal) {
    std::span<StructLiteralEntry> entries = mod.allocate_array<StructLiteralEntry>(struct_literal.entries.size());

    for (unsigned i = 0; i < struct_literal.entries.size(); i++) {
        const StructLiteralEntry &entry = struct_literal.entries[i];

        entries[i] = StructLiteralEntry{
            .ident = clone_ident(entry.ident),
            .value = clone_expr(entry.value),
            .field = nullptr,
        };
    }

    return mod.create(
        StructLiteral{
            .ast_node = struct_literal.ast_node,
            .type = clone_expr(struct_literal.type),
            .entries = entries,
        }
    );
}

UnionCaseLiteral *Cloner::clone_union_case_literal(const UnionCaseLiteral &union_case_literal) {
    return mod.create(
        UnionCaseLiteral{
            .ast_node = union_case_literal.ast_node,
            .type = clone_expr(union_case_literal.type),
            .args = clone_expr_span(union_case_literal.args),
        }
    );
}

MapLiteral *Cloner::clone_map_literal(const MapLiteral &map_literal) {
    std::span<MapLiteralEntry> entries = mod.allocate_array<MapLiteralEntry>(map_literal.entries.size());

    for (unsigned i = 0; i < map_literal.entries.size(); i++) {
        const MapLiteralEntry &entry = map_literal.entries[i];

        entries[i] = MapLiteralEntry{
            .key = clone_expr(entry.key),
            .value = clone_expr(entry.value),
        };
    }

    return mod.create(
        MapLiteral{
            .ast_node = map_literal.ast_node,
            .type = clone_expr(map_literal.type),
            .entries = entries,
        }
    );
}

ClosureLiteral *Cloner::clone_closure_literal(const ClosureLiteral &closure_literal) {
    return mod.create(
        ClosureLiteral{
            .ast_node = closure_literal.ast_node,
            .type = clone_expr(closure_literal.type),
            .func_type = clone_func_type_directly(closure_literal.func_type),
            .block = mod.create(clone_block(*closure_literal.block)),
        }
    );
}

SymbolExpr *Cloner::clone_symbol_expr(const SymbolExpr &symbol_expr) {
    return mod.create(
        SymbolExpr{
            .ast_node = symbol_expr.ast_node,
            .type = clone_expr(symbol_expr.type),
            .symbol = resolve_symbol(symbol_expr.symbol),
        }
    );
}

BinaryExpr *Cloner::clone_binary_expr(const BinaryExpr &binary_expr) {
    return mod.create(
        BinaryExpr{
            .ast_node = binary_expr.ast_node,
            .type = clone_expr(binary_expr.type),
            .op = binary_expr.op,
            .lhs = clone_expr(binary_expr.lhs),
            .rhs = clone_expr(binary_expr.rhs),
        }
    );
}

UnaryExpr *Cloner::clone_unary_expr(const UnaryExpr &unary_expr) {
    return mod.create(
        UnaryExpr{
            .ast_node = unary_expr.ast_node,
            .type = clone_expr(unary_expr.type),
            .op = unary_expr.op,
            .value = clone_expr(unary_expr.value),
        }
    );
}

CastExpr *Cloner::clone_cast_expr(const CastExpr &cast_expr) {
    return mod.create(
        CastExpr{
            .ast_node = cast_expr.ast_node,
            .type = clone_expr(cast_expr.type),
            .value = clone_expr(cast_expr.value),
        }
    );
}

IndexExpr *Cloner::clone_index_expr(const IndexExpr &index_expr) {
    return mod.create(
        IndexExpr{
            .ast_node = index_expr.ast_node,
            .type = clone_expr(index_expr.type),
            .base = clone_expr(index_expr.base),
            .index = clone_expr(index_expr.index),
        }
    );
}

CallExpr *Cloner::clone_call_expr(const CallExpr &call_expr) {
    return mod.create(
        CallExpr{
            .ast_node = call_expr.ast_node,
            .type = clone_expr(call_expr.type),
            .callee = clone_expr(call_expr.callee),
            .args = clone_expr_span(call_expr.args),
        }
    );
}

FieldExpr *Cloner::clone_field_expr(const FieldExpr & /*field_expr*/) {
    ASSERT_UNREACHABLE;
}

RangeExpr *Cloner::clone_range_expr(const RangeExpr &range_expr) {
    return mod.create(
        RangeExpr{
            .ast_node = range_expr.ast_node,
            .lhs = clone_expr(range_expr.lhs),
            .rhs = clone_expr(range_expr.rhs),
        }
    );
}

IfExpr *Cloner::clone_if_expr(const IfExpr &if_expr) {
    std::span<IfCondBranch> cond_branches = mod.allocate_array<IfCondBranch>(if_expr.cond_branches.size());

    for (unsigned i = 0; i < if_expr.cond_branches.size(); i++) {
        const IfCondBranch &if_cond_branch = if_expr.cond_branches[i];

        cond_branches[i] = IfCondBranch{
            .ast_node = if_cond_branch.ast_node,
            .condition = clone_expr(if_cond_branch.condition),
            .block = mod.create(clone_block(*if_cond_branch.block)),
        };
    }

    std::optional<IfElseBranch> else_branch;

    if (if_expr.else_branch) {
        else_branch = IfElseBranch{
            .ast_node = if_expr.else_branch->ast_node,
            .block = mod.create(clone_block(*if_expr.else_branch->block)),
        };
    }

    return mod.create(
        IfExpr{
            .ast_node = if_expr.ast_node,
            .type = clone_expr(if_expr.type),
            .cond_branches = cond_branches,
            .else_branch = else_branch,
        }
    );
}

ReturnExpr *Cloner::clone_return_expr(const ReturnExpr &return_expr) {
    return mod.create(
        ReturnExpr{
            .ast_node = return_expr.ast_node,
            .type = clone_expr(return_expr.type),
            .value = clone_expr(return_expr.value),
        }
    );
}

TryExpr *Cloner::clone_try_expr(const TryExpr &try_expr) {
    std::optional<TryExceptBranch> except_branch;
    std::optional<TryElseBranch> else_branch;

    if (try_expr.except_branch) {
        except_branch = TryExceptBranch{
            .ast_node = try_expr.except_branch->ast_node,
            .local = clone_local(try_expr.except_branch->local),
            .block = mod.create(clone_block(*try_expr.except_branch->block)),
        };
    }

    if (try_expr.else_branch) {
        else_branch = TryElseBranch{
            .ast_node = try_expr.else_branch->ast_node,
            .block = mod.create(clone_block(*try_expr.else_branch->block)),
        };
    }

    return mod.create(
        TryExpr{
            .ast_node = try_expr.ast_node,
            .type = clone_expr(try_expr.type),
            .value = clone_expr(try_expr.value),
            .except_branch = except_branch,
            .else_branch = else_branch,
            .return_type = clone_expr(try_expr.return_type),
        }
    );
}

TupleExpr *Cloner::clone_tuple_expr(const TupleExpr &tuple_expr) {
    return mod.create(
        TupleExpr{
            .ast_node = tuple_expr.ast_node,
            .type = clone_expr(tuple_expr.type),
            .exprs = clone_expr_span(tuple_expr.exprs),
        }
    );
}

CoercionExpr *Cloner::clone_coercion_expr(const CoercionExpr &coercion_expr) {
    return mod.create(
        CoercionExpr{
            .ast_node = coercion_expr.ast_node,
            .type = clone_expr(coercion_expr.type),
            .value = clone_expr(coercion_expr.value),
        }
    );
}

SpecializeExpr *Cloner::clone_specialize_expr(const SpecializeExpr &specialize_expr) {
    return mod.create(
        SpecializeExpr{
            .ast_node = specialize_expr.ast_node,
            .type = clone_expr(specialize_expr.type),
            .symbol = specialize_expr.symbol,
            .args = clone_expr_span(specialize_expr.args),
        }
    );
}

PrimitiveType *Cloner::clone_primitive_type(const PrimitiveType &primitive_type) {
    return mod.create(
        PrimitiveType{
            .ast_node = primitive_type.ast_node,
            .primitive = primitive_type.primitive,
        }
    );
}

PointerType *Cloner::clone_pointer_type(const PointerType &pointer_type) {
    return mod.create(
        PointerType{
            .ast_node = pointer_type.ast_node,
            .base_type = clone_expr(pointer_type.base_type),
        }
    );
}

StaticArrayType *Cloner::clone_static_array_type(const StaticArrayType &static_array_type) {
    return mod.create(
        StaticArrayType{
            .ast_node = static_array_type.ast_node,
            .base_type = clone_expr(static_array_type.base_type),
            .length = clone_expr(static_array_type.length),
        }
    );
}

FuncType *Cloner::clone_func_type(const FuncType &func_type) {
    return mod.create(clone_func_type_directly(func_type));
}

OptionalType *Cloner::clone_optional_type(const OptionalType &optional_type) {
    return mod.create(
        OptionalType{
            .ast_node = optional_type.ast_node,
            .base_type = clone_expr(optional_type.base_type),
        }
    );
}

ResultType *Cloner::clone_result_type(const ResultType &result_type) {
    return mod.create(
        ResultType{
            .ast_node = result_type.ast_node,
            .value_type = clone_expr(result_type.value_type),
            .error_type = clone_expr(result_type.error_type),
        }
    );
}

ArrayType *Cloner::clone_array_type(const ArrayType &array_type) {
    return mod.create(
        ArrayType{
            .ast_node = array_type.ast_node,
            .base_type = clone_expr(array_type.base_type),
        }
    );
}

MapType *Cloner::clone_map_type(const MapType &map_type) {
    return mod.create(
        MapType{
            .ast_node = map_type.ast_node,
            .key_type = map_type.key_type,
            .value_type = map_type.value_type,
        }
    );
}

ClosureType *Cloner::clone_closure_type(const ClosureType &closure_type) {
    return mod.create(
        ClosureType{
            .ast_node = closure_type.ast_node,
            .func_type = clone_func_type_directly(closure_type.func_type),
        }
    );
}

ReferenceType *Cloner::clone_reference_type(const ReferenceType &reference_type) {
    return mod.create(
        ReferenceType{
            .ast_node = reference_type.ast_node,
            .mut = reference_type.mut,
            .base_type = clone_expr(reference_type.base_type),
        }
    );
}

NeverType *Cloner::clone_never_type(const NeverType &never_type) {
    return mod.create(
        NeverType{
            .ast_node = never_type.ast_node,
        }
    );
}

IdentExpr *Cloner::clone_ident_expr(const IdentExpr &ident_expr) {
    return mod.create(
        IdentExpr{
            .ast_node = ident_expr.ast_node,
            .value = mod.create_string(ident_expr.value),
        }
    );
}

StarExpr *Cloner::clone_star_expr(const StarExpr &star_expr) {
    return mod.create(
        StarExpr{
            .ast_node = star_expr.ast_node,
            .value = clone_expr(star_expr.value),
        }
    );
}

BracketExpr *Cloner::clone_bracket_expr(const BracketExpr &bracket_expr) {
    return mod.create(
        BracketExpr{
            .ast_node = bracket_expr.ast_node,
            .lhs = clone_expr(bracket_expr.lhs),
            .rhs = clone_expr_span(bracket_expr.rhs),
        }
    );
}

DotExpr *Cloner::clone_dot_expr(const DotExpr &dot_expr) {
    return mod.create(
        DotExpr{
            .ast_node = dot_expr.ast_node,
            .lhs = clone_expr(dot_expr.lhs),
            .rhs = dot_expr.rhs,
        }
    );
}

PseudoType *Cloner::clone_pseudo_type(const PseudoType &pseudo_type) {
    return mod.create(
        PseudoType{
            .kind = pseudo_type.kind,
        }
    );
}

MetaAccess *Cloner::clone_meta_access(const MetaAccess &meta_access) {
    return mod.create(
        MetaAccess{
            .ast_node = meta_access.ast_node,
            .expr = clone_expr(meta_access.expr),
        }
    );
}

MetaFieldExpr *Cloner::clone_meta_field_expr(const MetaFieldExpr &meta_field_expr) {
    return mod.create(
        MetaFieldExpr{
            .ast_node = meta_field_expr.ast_node,
            .type = clone_expr(meta_field_expr.type),
            .base = clone_expr(meta_field_expr.base),
            .field = meta_field_expr.field,
        }
    );
}

MetaCallExpr *Cloner::clone_meta_call_expr(const MetaCallExpr &meta_call_expr) {
    return mod.create(
        MetaCallExpr{
            .ast_node = meta_call_expr.ast_node,
            .type = clone_expr(meta_call_expr.type),
            .callee = clone_expr(meta_call_expr.callee),
            .args = clone_expr_span(meta_call_expr.args),
        }
    );
}

InitExpr *Cloner::clone_init_expr(const InitExpr &init_expr) {
    return mod.create(
        InitExpr{
            .ast_node = init_expr.ast_node,
            .type = clone_expr(init_expr.type),
            .value = clone_expr(init_expr.value),
            .resource = init_expr.resource,
        }
    );
}

MoveExpr *Cloner::clone_move_expr(const MoveExpr &move_expr) {
    return mod.create(
        MoveExpr{
            .ast_node = move_expr.ast_node,
            .type = clone_expr(move_expr.type),
            .value = clone_expr(move_expr.value),
            .resource = move_expr.resource,
        }
    );
}

DeinitExpr *Cloner::clone_deinit_expr(const DeinitExpr &deinit_expr) {
    return mod.create(
        DeinitExpr{
            .ast_node = deinit_expr.ast_node,
            .type = clone_expr(deinit_expr.type),
            .value = clone_expr(deinit_expr.value),
            .resource = deinit_expr.resource,
        }
    );
}

TypeCheckExpr *Cloner::clone_type_check_expr(const TypeCheckExpr &type_check_expr) {
    return mod.create(
        TypeCheckExpr{
            .ast_node = type_check_expr.ast_node,
            .type = clone_expr(type_check_expr.type),
            .type_to_check = clone_expr(type_check_expr.type_to_check),
            .constraint = clone_expr(type_check_expr.constraint),
        }
    );
}

BuiltinExpr *Cloner::clone_builtin_expr(const BuiltinExpr &builtin_expr) {
    return mod.create(
        BuiltinExpr{
            .ast_node = builtin_expr.ast_node,
            .type = clone_expr(builtin_expr.type),
            .builtin = builtin_expr.builtin,
            .args = clone_expr_span(builtin_expr.args),
        }
    );
}

PlaceholderExpr *Cloner::clone_placeholder_expr(const PlaceholderExpr &placeholder_expr) {
    PlaceholderExpr::Kind kind;

    if (std::holds_alternative<PlaceholderExpr::GenericMethod>(placeholder_expr.kind)) {
        kind = placeholder_expr.kind;
    } else if (auto binary_expr = std::get_if<PlaceholderExpr::BinaryExpr>(&placeholder_expr.kind)) {
        kind = PlaceholderExpr::BinaryExpr{
            .op = binary_expr->op,
            .lhs = clone_expr(binary_expr->lhs),
            .rhs = clone_expr(binary_expr->rhs),
        };
    } else if (auto unary_expr = std::get_if<PlaceholderExpr::UnaryExpr>(&placeholder_expr.kind)) {
        kind = PlaceholderExpr::UnaryExpr{
            .op = unary_expr->op,
            .value = clone_expr(unary_expr->value),
        };
    } else {
        ASSERT_UNREACHABLE;
    }

    return mod.create(
        PlaceholderExpr{
            .ast_node = placeholder_expr.ast_node,
            .type = clone_expr(placeholder_expr.type),
            .kind = kind,
        }
    );
}

SymbolTable *Cloner::push_symbol_table(SymbolTable *parent_if_empty) {
    SymbolTable *symbol_table = mod.create(
        SymbolTable{
            .parent = symbol_tables.empty() ? parent_if_empty : symbol_tables.top(),
            .symbols = {},
        }
    );

    symbol_tables.push(symbol_table);
    return symbol_table;
}

Symbol Cloner::resolve_symbol(Symbol symbol) {
    auto iter = symbol_map.find(symbol);
    return iter == symbol_map.end() ? symbol : iter->second;
}

FuncType Cloner::clone_func_type_directly(const FuncType &func_type) {
    std::span<Param> params = mod.allocate_array<Param>(func_type.params.size());

    for (unsigned i = 0; i < func_type.params.size(); i++) {
        const Param &param = func_type.params[i];

        params[i] = Param{
            .ast_node = param.ast_node,
            .name = param.name,
            .type = clone_expr(param.type),
            .attrs = clone_attrs(param.attrs),
        };
    }

    return FuncType{
        .ast_node = func_type.ast_node,
        .params = params,
        .return_type = clone_expr(func_type.return_type),
    };
}

Local Cloner::clone_local(const Local &local) {
    return Local{
        .name = local.name,
        .type = clone_expr(local.type),
        .attrs = clone_attrs(local.attrs),
    };
}

Attributes *Cloner::clone_attrs(const Attributes *attrs) {
    return attrs ? mod.create(*attrs) : nullptr;
}

MetaBlock Cloner::clone_meta_block(const MetaBlock &meta_block) {
    if (auto block = std::get_if<Block *>(&meta_block)) {
        return mod.create(clone_block(**block));
    } else if (auto decl_block = std::get_if<DeclBlock *>(&meta_block)) {
        return mod.create(clone_decl_block(**decl_block));
    } else {
        ASSERT_UNREACHABLE;
    }
}

Ident Cloner::clone_ident(const Ident &ident) {
    return Ident{
        .ast_node = ident.ast_node,
        .value = mod.create_string(ident.value),
    };
}

Error *Cloner::clone_error(const Error &error) {
    return mod.create(
        Error{
            .ast_node = error.ast_node,
        }
    );
}

} // namespace banjo::sir
