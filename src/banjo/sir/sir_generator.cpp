#include "sir_generator.hpp"

#include "banjo/ast/ast_node.hpp"
#include "banjo/sir/sir.hpp"
#include "banjo/utils/escaped_string.hpp"
#include "banjo/utils/macros.hpp"
#include "banjo/utils/timing.hpp"
#include "banjo/utils/unicode.hpp"

#include <optional>
#include <string>
#include <vector>

namespace banjo {

sir::Unit SIRGenerator::generate(ModuleList &mods) {
    PROFILE_SCOPE("sir generator");

    sir::Unit sir_unit;

    for (const std::unique_ptr<SourceFile> &file : mods) {
        file->sir_mod = sir_unit.create_mod();
        sir_unit.mods.push_back(file->sir_mod);
        sir_unit.mods_by_path.insert({file->mod_path, file->sir_mod});
    }

    for (const std::unique_ptr<SourceFile> &file : mods) {
        generate_mod(file->ast_mod.get(), *file->sir_mod);
    }

    return sir_unit;
}

sir::Module SIRGenerator::generate(ASTModule *node) {
    sir::Module sir_mod;
    generate_mod(node, sir_mod);
    return sir_mod;
}

void SIRGenerator::regenerate_mod(sir::Unit &unit, ASTModule *mod) {
    sir::Module *sir_mod = unit.mods_by_path.at(mod->file.mod_path);
    generate_mod(mod, *sir_mod);
}

void SIRGenerator::generate_mod(ASTModule *node, sir::Module &out_sir_mod) {
    cur_sir_mod = &out_sir_mod;
    out_sir_mod.path = node->file.mod_path;
    out_sir_mod.block = generate_decl_block(node->get_block());
    out_sir_mod.stage = sir::SemaStage::NAME;
}

sir::DeclBlock SIRGenerator::generate_decl_block(ASTNode *node) {
    sir::SymbolTable *symbol_table = create(
        sir::SymbolTable{
            .parent = scopes.empty() ? nullptr : get_scope().symbol_table,
            .symbols{},
        }
    );

    sir::DeclBlock sir_block{
        .ast_node = node,
        .decls{},
        .symbol_table = symbol_table,
    };

    if (scopes.empty()) {
        scopes.push({
            .symbol_table = symbol_table,
        });
    } else {
        push_scope().symbol_table = symbol_table;
    }

    for (ASTNode *child = node->first_child; child; child = child->next_sibling) {
        sir_block.decls.push_back(generate_decl(child));
    }

    pop_scope();

    return sir_block;
}

sir::Decl SIRGenerator::generate_decl(ASTNode *node) {
    sir::Attributes *attrs = nullptr;

    if (node->type == AST_ATTRIBUTE_WRAPPER) {
        ASTNode *attrs_node = node->first_child;
        node = attrs_node->next_sibling;

        attrs = generate_attrs(attrs_node);
    }

    switch (node->type) {
        case AST_FUNC_DEF: return generate_func_def(node, attrs);
        case AST_GENERIC_FUNC_DEF: return generate_generic_func(node, attrs);
        case AST_FUNC_DECL: return generate_func_decl(node);
        case AST_NATIVE_FUNC_DECL: return generate_native_func(node, attrs);
        case AST_CONST_DEF: return generate_const(node);
        case AST_STRUCT_DEF: return generate_struct(node, attrs);
        case AST_GENERIC_STRUCT_DEF: return generate_generic_struct(node, attrs);
        case AST_ENUM_DEF: return generate_enum(node);
        case AST_UNION_DEF: return generate_union(node);
        case AST_UNION_CASE: return generate_union_case(node);
        case AST_PROTO_DEF: return generate_proto(node);
        case AST_GENERIC_PROTO_DEF: return generate_generic_proto(node);
        case AST_TYPE_ALIAS_DEF: return generate_type_alias(node);
        case AST_GENERIC_TYPE_ALIAS_DEF: return generate_generic_type_alias(node);
        case AST_VAR_DEF: return generate_var_decl(node, attrs);
        case AST_NATIVE_VAR_DECL: return generate_native_var_decl(node, attrs);
        case AST_USE_DECL: return generate_use_decl(node);
        case AST_META_IF_STMT: return generate_meta_if_stmt(node, MetaBlockKind::DECL);
        case AST_IDENTIFIER: return generate_error_decl(node);
        // case AST_COMPLETION_TOKEN: return generate_completion_token(node);
        default: return generate_error_decl(node);
    }
}

sir::Decl SIRGenerator::generate_func_def(ASTNode *node, sir::Attributes *attrs) {
    ASTNode *qualifiers_node = node->first_child;
    ASTNode *name_node = qualifiers_node->next_sibling;
    ASTNode *params_node = name_node->next_sibling;
    ASTNode *return_type_node = params_node->next_sibling;
    ASTNode *block_node = return_type_node->next_sibling;

    return create(
        sir::FuncDef{
            .ast_node = node,
            .ident = generate_ident(name_node),
            .type = generate_func_type(params_node, return_type_node),
            .block = generate_block(block_node),
            .attrs = attrs,
            .generic_params = get_scope().generic_params,
            .stage = sir::SemaStage::NAME,
        }
    );
}

sir::Decl SIRGenerator::generate_generic_func(ASTNode *node, sir::Attributes *attrs) {
    ASTNode *qualifiers_node = node->first_child;
    ASTNode *name_node = qualifiers_node->next_sibling;
    ASTNode *generic_params_node = name_node->next_sibling;
    ASTNode *params_node = generic_params_node->next_sibling;
    ASTNode *return_type_node = params_node->next_sibling;
    ASTNode *block_node = return_type_node->next_sibling;

    return create(
        sir::FuncDef{
            .ast_node = node,
            .ident = generate_ident(name_node),
            .type = generate_func_type(params_node, return_type_node),
            .block = generate_block(block_node),
            .attrs = attrs,
            .generic_params = generate_generic_param_list(generic_params_node),
            .stage = sir::SemaStage::NAME,
        }
    );
}

sir::Decl SIRGenerator::generate_func_decl(ASTNode *node) {
    ASTNode *qualifiers_node = node->first_child;
    ASTNode *name_node = qualifiers_node->next_sibling;
    ASTNode *params_node = name_node->next_sibling;
    ASTNode *return_type_node = params_node->next_sibling;

    return create(
        sir::FuncDecl{
            .ast_node = node,
            .ident = generate_ident(name_node),
            .type = generate_func_type(params_node, return_type_node),
            .generic_params = get_scope().generic_params,
            .stage = sir::SemaStage::NAME,
        }
    );
}

sir::Decl SIRGenerator::generate_native_func(ASTNode *node, sir::Attributes *attrs) {
    ASTNode *qualifiers_node = node->first_child;
    ASTNode *name_node = qualifiers_node->next_sibling;
    ASTNode *params_node = name_node->next_sibling;
    ASTNode *return_type_node = params_node->next_sibling;

    return create(
        sir::NativeFuncDecl{
            .ast_node = node,
            .ident = generate_ident(name_node),
            .type = generate_func_type(params_node, return_type_node),
            .attrs = attrs,
            .stage = sir::SemaStage::NAME,
        }
    );
}

sir::Decl SIRGenerator::generate_const(ASTNode *node) {
    ASTNode *name_node = node->first_child;
    ASTNode *type_node = name_node->next_sibling;
    ASTNode *value_node = type_node->next_sibling;

    return create(
        sir::ConstDef{
            .ast_node = node,
            .ident = generate_ident(name_node),
            .type = generate_expr(type_node),
            .value = generate_expr(value_node),
        }
    );
}

sir::Decl SIRGenerator::generate_struct(ASTNode *node, sir::Attributes *attrs) {
    ASTNode *name_node = node->first_child;
    ASTNode *impls_node = name_node->next_sibling;
    ASTNode *block_node = impls_node->next_sibling;

    sir::StructDef *struct_def = create(
        sir::StructDef{
            .ast_node = node,
            .ident = generate_ident(name_node),
            .block{},
            .role = sir::StructDef::Role::NONE,
            .fields{},
            .impls = generate_expr_list(impls_node),
            .attrs = attrs,
            .generic_params = get_scope().generic_params,
        }
    );

    push_scope().struct_def = struct_def;
    struct_def->block = generate_decl_block(block_node);
    pop_scope();

    return struct_def;
}

sir::Decl SIRGenerator::generate_generic_struct(ASTNode *node, sir::Attributes *attrs) {
    ASTNode *name_node = node->first_child;
    ASTNode *generic_params_node = name_node->next_sibling;
    ASTNode *impls_node = generic_params_node->next_sibling;
    ASTNode *block_node = impls_node->next_sibling;

    sir::StructDef *struct_def = create(
        sir::StructDef{
            .ast_node = node,
            .ident = generate_ident(name_node),
            .block{},
            .fields{},
            .impls = generate_expr_list(impls_node),
            .attrs = attrs,
            .generic_params = generate_generic_param_list(generic_params_node),
        }
    );

    Scope &scope = push_scope();
    scope.struct_def = struct_def;
    scope.generic_params = struct_def->generic_params;
    struct_def->block = generate_decl_block(block_node);
    pop_scope();

    return struct_def;
}

sir::Decl SIRGenerator::generate_var_decl(ASTNode *node, sir::Attributes *attrs) {
    ASTNode *name_node = node->first_child;
    ASTNode *type_node = name_node->next_sibling;
    ASTNode *value_node = type_node->next_sibling;

    return create(
        sir::VarDecl{
            .ast_node = node,
            .ident = generate_ident(name_node),
            .type = generate_expr(type_node),
            .value = value_node ? generate_expr(value_node) : nullptr,
            .attrs = attrs,
            .stage = sir::SemaStage::NAME,
        }
    );
}

sir::Decl SIRGenerator::generate_native_var_decl(ASTNode *node, sir::Attributes *attrs) {
    ASTNode *name_node = node->first_child;
    ASTNode *type_node = name_node->next_sibling;

    return create(
        sir::NativeVarDecl{
            .ast_node = node,
            .ident = generate_ident(name_node),
            .type = generate_expr(type_node),
            .attrs = attrs,
            .stage = sir::SemaStage::NAME,
        }
    );
}

sir::Decl SIRGenerator::generate_enum(ASTNode *node) {
    ASTNode *name_node = node->first_child;
    ASTNode *variants_node = name_node->next_sibling;

    // TODO: The parser should create a block node instead of a variant list node so this hack can be removed.
    ASTNode dummy_block_node;
    sir::DeclBlock block = generate_decl_block(&dummy_block_node);

    for (ASTNode *variant_node = variants_node->first_child; variant_node; variant_node = variant_node->next_sibling) {
        ASTNode *name_node = variant_node->first_child;
        ASTNode *value_node = name_node->next_sibling;

        block.decls.push_back(create(
            sir::EnumVariant{
                .ast_node = variant_node,
                .ident = generate_ident(name_node),
                .value = value_node ? generate_expr(value_node) : nullptr,
                .stage = sir::SemaStage::NAME,
            }
        ));
    }

    return create(
        sir::EnumDef{
            .ast_node = node,
            .ident = generate_ident(name_node),
            .block = block,
            .stage = sir::SemaStage::NAME,
        }
    );
}

sir::Decl SIRGenerator::generate_union(ASTNode *node) {
    ASTNode *name_node = node->first_child;
    ASTNode *block_node = name_node->next_sibling;

    return create(
        sir::UnionDef{
            .ast_node = node,
            .ident = generate_ident(name_node),
            .block = generate_decl_block(block_node),
            .cases{},
            .stage = sir::SemaStage::NAME,
        }
    );
}

sir::Decl SIRGenerator::generate_union_case(ASTNode *node) {
    ASTNode *name_node = node->first_child;
    ASTNode *fields_node = name_node->next_sibling;

    return create(
        sir::UnionCase{
            .ast_node = node,
            .ident = generate_ident(name_node),
            .fields = generate_union_case_fields(fields_node),
            .stage = sir::SemaStage::NAME,
        }
    );
}

sir::Decl SIRGenerator::generate_proto(ASTNode *node) {
    ASTNode *name_node = node->first_child;
    ASTNode *block_node = name_node->next_sibling;

    return create(
        sir::ProtoDef{
            .ast_node = node,
            .ident = generate_ident(name_node),
            .block = generate_decl_block(block_node),
            .role = sir::ProtoDef::Role::NONE,
            .func_decls{},
            .generic_params{},
            .stage = sir::SemaStage::NAME,
        }
    );
}

sir::Decl SIRGenerator::generate_generic_proto(ASTNode *node) {
    ASTNode *name_node = node->first_child;
    ASTNode *generic_params_node = name_node->next_sibling;
    ASTNode *block_node = generic_params_node->next_sibling;

    sir::ProtoDef *proto_def = create(
        sir::ProtoDef{
            .ast_node = node,
            .ident = generate_ident(name_node),
            .block = generate_decl_block(block_node),
            .func_decls{},
            .generic_params = generate_generic_param_list(generic_params_node),
            .stage = sir::SemaStage::NAME,
        }
    );

    Scope &scope = push_scope();
    scope.generic_params = proto_def->generic_params;
    proto_def->block = generate_decl_block(block_node);
    pop_scope();

    return proto_def;
}

sir::Decl SIRGenerator::generate_type_alias(ASTNode *node) {
    ASTNode *name_node = node->first_child;
    ASTNode *underlying_type_node = name_node->next_sibling;

    return create(
        sir::TypeAlias{
            .ast_node = node,
            .ident = generate_ident(name_node),
            .type = generate_expr(underlying_type_node),
            .generic_params{},
            .symbol_table = create(sir::SymbolTable{.parent = get_scope().symbol_table}),
            .stage = sir::SemaStage::NAME,
        }
    );
}

sir::Decl SIRGenerator::generate_generic_type_alias(ASTNode *node) {
    ASTNode *name_node = node->first_child;
    ASTNode *generic_params_node = name_node->next_sibling;
    ASTNode *underlying_type_node = generic_params_node->next_sibling;

    return create(
        sir::TypeAlias{
            .ast_node = node,
            .ident = generate_ident(name_node),
            .type = generate_expr(underlying_type_node),
            .generic_params = generate_generic_param_list(generic_params_node),
            .symbol_table = create(sir::SymbolTable{.parent = get_scope().symbol_table}),
            .stage = sir::SemaStage::NAME,
        }
    );
}

sir::Decl SIRGenerator::generate_use_decl(ASTNode *node) {
    ASTNode *root_item_node = node->first_child;

    return create(
        sir::UseDecl{
            .ast_node = node,
            .root_item = generate_use_item(root_item_node),
        }
    );
}

sir::Decl SIRGenerator::generate_error_decl(ASTNode *node) {
    return create(
        sir::Error{
            .ast_node = node,
        }
    );
}

sir::Ident SIRGenerator::generate_ident(ASTNode *node) {
    return sir::Ident{
        .ast_node = node,
        .value = node->value,
    };
}

sir::Block SIRGenerator::generate_block(ASTNode *node) {
    sir::SymbolTable *symbol_table = create(sir::SymbolTable{.parent = get_scope().symbol_table});

    sir::Block sir_block{
        .ast_node = node,
        .stmts{},
        .symbol_table = symbol_table,
    };

    push_scope().symbol_table = symbol_table;

    for (ASTNode *child = node->first_child; child; child = child->next_sibling) {
        sir_block.stmts.push_back(generate_stmt(child));
    }

    pop_scope();

    return sir_block;
}

sir::MetaBlock SIRGenerator::generate_meta_block(ASTNode *node, MetaBlockKind kind) {
    switch (kind) {
        case MetaBlockKind::DECL: return create(generate_decl_block(node));
        case MetaBlockKind::STMT: return create(generate_block(node));
    }
}

sir::Stmt SIRGenerator::generate_stmt(ASTNode *node) {
    sir::Attributes *attrs = nullptr;

    if (node->type == AST_ATTRIBUTE_WRAPPER) {
        ASTNode *attrs_node = node->first_child;
        node = attrs_node->next_sibling;

        attrs = generate_attrs(attrs_node);
    }

    switch (node->type) {
        case AST_VAR_DEF: return generate_var_stmt(node, attrs);
        case AST_TYPELESS_VAR_DEF: return generate_typeless_var_stmt(node, attrs);
        case AST_REF_VAR_DEF: return generate_ref_stmt(node, attrs, false);
        case AST_TYPELESS_REF_VAR_DEF: return generate_typeless_ref_stmt(node, attrs, false);
        case AST_REF_MUT_VAR_DEF: return generate_ref_stmt(node, attrs, true);
        case AST_TYPELESS_REF_MUT_VAR_DEF: return generate_typeless_ref_stmt(node, attrs, true);
        case AST_ASSIGN_STMT: return generate_assign_stmt(node);
        case AST_ADD_ASSIGN_STMT: return generate_comp_assign_stmt(node, sir::BinaryOp::ADD);
        case AST_SUB_ASSIGN_STMT: return generate_comp_assign_stmt(node, sir::BinaryOp::SUB);
        case AST_MUL_ASSIGN_STMT: return generate_comp_assign_stmt(node, sir::BinaryOp::MUL);
        case AST_DIV_ASSIGN_STMT: return generate_comp_assign_stmt(node, sir::BinaryOp::DIV);
        case AST_MOD_ASSIGN_STMT: return generate_comp_assign_stmt(node, sir::BinaryOp::MOD);
        case AST_BIT_AND_ASSIGN_STMT: return generate_comp_assign_stmt(node, sir::BinaryOp::BIT_AND);
        case AST_BIT_OR_ASSIGN_STMT: return generate_comp_assign_stmt(node, sir::BinaryOp::BIT_OR);
        case AST_BIT_XOR_ASSIGN_STMT: return generate_comp_assign_stmt(node, sir::BinaryOp::BIT_XOR);
        case AST_SHL_ASSIGN_STMT: return generate_comp_assign_stmt(node, sir::BinaryOp::SHL);
        case AST_SHR_ASSIGN_STMT: return generate_comp_assign_stmt(node, sir::BinaryOp::SHR);
        case AST_SWITCH_STMT: return generate_switch_stmt(node);
        case AST_TRY_STMT: return generate_try_stmt(node);
        case AST_WHILE_STMT: return generate_while_stmt(node);
        case AST_FOR_STMT: return generate_for_stmt(node);
        case AST_FOR_REF_STMT: return generate_for_stmt(node);
        case AST_FOR_REF_MUT_STMT: return generate_for_stmt(node);
        case AST_CONTINUE_STMT: return generate_continue_stmt(node);
        case AST_BREAK_STMT: return generate_break_stmt(node);
        case AST_META_IF_STMT: return generate_meta_if_stmt(node, MetaBlockKind::STMT);
        case AST_META_FOR_STMT: return generate_meta_for_stmt(node, MetaBlockKind::STMT);
        case AST_EXPR_STMT: return generate_expr_stmt(node);
        case AST_BLOCK: return create(generate_block(node));
        case AST_COMPLETION_TOKEN: return create(generate_expr(node));
        default: return generate_error_stmt(node);
    }
}

sir::Stmt SIRGenerator::generate_expr_stmt(ASTNode *node) {
    ASTNode *expr_node = node->first_child;
    return create(generate_expr(expr_node));
}

sir::Stmt SIRGenerator::generate_var_stmt(ASTNode *node, sir::Attributes *attrs) {
    ASTNode *name_node = node->first_child;
    ASTNode *type_node = name_node->next_sibling;
    ASTNode *value_node = type_node->next_sibling;

    return create(
        sir::VarStmt{
            .ast_node = node,
            .local = generate_local(name_node, type_node, attrs),
            .value = value_node ? generate_expr(value_node) : nullptr,
        }
    );
}

sir::Stmt SIRGenerator::generate_typeless_var_stmt(ASTNode *node, sir::Attributes *attrs) {
    ASTNode *name_node = node->first_child;
    ASTNode *value_node = name_node->next_sibling;

    return create(
        sir::VarStmt{
            .ast_node = node,
            .local = generate_local(name_node, nullptr, attrs),
            .value = generate_expr(value_node),
        }
    );
}

sir::Stmt SIRGenerator::generate_ref_stmt(ASTNode *node, sir::Attributes *attrs, bool mut) {
    ASTNode *name_node = node->first_child;
    ASTNode *type_node = name_node->next_sibling;
    ASTNode *value_node = type_node->next_sibling;

    sir::Local local = generate_local(name_node, type_node, attrs);

    local.type = create(
        sir::ReferenceType{
            .ast_node = local.type.get_ast_node(),
            .mut = mut,
            .base_type = local.type,
        }
    );

    return create(
        sir::VarStmt{
            .ast_node = node,
            .local = local,
            .value = value_node ? generate_expr(value_node) : nullptr,
        }
    );
}

sir::Stmt SIRGenerator::generate_typeless_ref_stmt(ASTNode *node, sir::Attributes *attrs, bool mut) {
    ASTNode *name_node = node->first_child;
    ASTNode *value_node = name_node->next_sibling;

    sir::Local local = generate_local(name_node, nullptr, attrs);

    local.type = create(
        sir::ReferenceType{
            .ast_node = nullptr,
            .mut = mut,
            .base_type = nullptr,
        }
    );

    return create(
        sir::VarStmt{
            .ast_node = node,
            .local = local,
            .value = value_node ? generate_expr(value_node) : nullptr,
        }
    );
}

sir::Stmt SIRGenerator::generate_assign_stmt(ASTNode *node) {
    ASTNode *lhs_node = node->first_child;
    ASTNode *rhs_node = lhs_node->next_sibling;

    return create(
        sir::AssignStmt{
            .ast_node = node,
            .lhs = generate_expr(lhs_node),
            .rhs = generate_expr(rhs_node),
        }
    );
}

sir::Stmt SIRGenerator::generate_comp_assign_stmt(ASTNode *node, sir::BinaryOp op) {
    ASTNode *lhs_node = node->first_child;
    ASTNode *rhs_node = lhs_node->next_sibling;

    return create(
        sir::CompAssignStmt{
            .ast_node = node,
            .op = op,
            .lhs = generate_expr(lhs_node),
            .rhs = generate_expr(rhs_node),
        }
    );
}

sir::Stmt SIRGenerator::generate_switch_stmt(ASTNode *node) {
    ASTNode *value_node = node->first_child;
    ASTNode *cases_node = value_node->next_sibling;

    std::vector<sir::SwitchCaseBranch> case_branches;

    for (ASTNode *child = cases_node->first_child; child; child = child->next_sibling) {
        ASTNode *name_node = child->first_child;
        ASTNode *type_node = name_node->next_sibling;
        ASTNode *block_node = type_node->next_sibling;

        case_branches.push_back(
            sir::SwitchCaseBranch{
                .ast_node = child,
                .local = generate_local(name_node, type_node, nullptr),
                .block = create(generate_block(block_node)),
            }
        );
    }

    return create(
        sir::SwitchStmt{
            .ast_node = node,
            .value = generate_expr(value_node),
            .case_branches = create_array<sir::SwitchCaseBranch>(case_branches),
        }
    );
}

sir::Stmt SIRGenerator::generate_try_stmt(ASTNode *node) {
    sir::TryStmt sir_try_stmt{
        .ast_node = node,
    };

    for (ASTNode *child = node->first_child; child; child = child->next_sibling) {
        if (child->type == AST_TRY_SUCCESS_BRANCH) {
            ASTNode *name_node = child->first_child;
            ASTNode *expr_node = name_node->next_sibling;
            ASTNode *block_node = expr_node->next_sibling;

            sir_try_stmt.success_branch = sir::TrySuccessBranch{
                .ast_node = child,
                .ident = generate_ident(name_node),
                .expr = generate_expr(expr_node),
                .block = create(generate_block(block_node)),
            };
        } else if (child->type == AST_TRY_EXCEPT_BRANCH) {
            ASTNode *name_node = child->first_child;
            ASTNode *block_node = name_node->next_sibling;

            sir_try_stmt.except_branch = sir::TryExceptBranch{
                .ast_node = child,
                .local = generate_local(name_node, nullptr, nullptr),
                .block = create(generate_block(block_node)),
            };
        } else if (child->type == AST_TRY_ELSE_BRANCH) {
            ASTNode *block_node = child->first_child;

            sir_try_stmt.else_branch = sir::TryElseBranch{
                .ast_node = child,
                .block = create(generate_block(block_node)),
            };
        } else {
            ASSERT_UNREACHABLE;
        }
    }

    return create(sir_try_stmt);
}

sir::Stmt SIRGenerator::generate_while_stmt(ASTNode *node) {
    ASTNode *condition_node = node->first_child;
    ASTNode *block_node = condition_node->next_sibling;

    return create(
        sir::WhileStmt{
            .ast_node = node,
            .condition = generate_expr(condition_node),
            .block = create(generate_block(block_node)),
        }
    );
}

sir::Stmt SIRGenerator::generate_for_stmt(ASTNode *node) {
    ASTNode *name_node = node->first_child;
    ASTNode *range_node = name_node->next_sibling;
    ASTNode *block_node = range_node->next_sibling;

    sir::IterKind iter_kind;

    switch (node->type) {
        case AST_FOR_STMT: iter_kind = sir::IterKind::MOVE; break;
        case AST_FOR_REF_STMT: iter_kind = sir::IterKind::REF; break;
        case AST_FOR_REF_MUT_STMT: iter_kind = sir::IterKind::MUT; break;
        default: ASSERT_UNREACHABLE;
    }

    return create(
        sir::ForStmt{
            .ast_node = node,
            .iter_kind = iter_kind,
            .ident = generate_ident(name_node),
            .range = generate_expr(range_node),
            .block = create(generate_block(block_node)),
        }
    );
}

sir::Stmt SIRGenerator::generate_continue_stmt(ASTNode *node) {
    return create(
        sir::ContinueStmt{
            .ast_node = node,
        }
    );
}

sir::Stmt SIRGenerator::generate_break_stmt(ASTNode *node) {
    return create(
        sir::BreakStmt{
            .ast_node = node,
        }
    );
}

sir::MetaIfStmt *SIRGenerator::generate_meta_if_stmt(ASTNode *node, MetaBlockKind kind) {
    std::vector<sir::MetaIfCondBranch> cond_branches;
    std::optional<sir::MetaIfElseBranch> else_branch;

    for (ASTNode *child = node->first_child; child; child = child->next_sibling) {
        if (child->type == AST_META_IF_BRANCH || child->type == AST_META_ELSE_IF_BRANCH) {
            ASTNode *condition_node = child->first_child;
            ASTNode *block_node = condition_node->next_sibling;

            cond_branches.push_back({
                .ast_node = child,
                .condition = generate_expr(condition_node),
                .block = generate_meta_block(block_node, kind),
            });
        } else if (child->type == AST_META_ELSE_BRANCH) {
            ASTNode *block_node = child->first_child;

            else_branch = sir::MetaIfElseBranch{
                .ast_node = child,
                .block = generate_meta_block(block_node, kind),
            };
        } else {
            ASSERT_UNREACHABLE;
        }
    }

    return create(
        sir::MetaIfStmt{
            .ast_node = node,
            .cond_branches = create_array<sir::MetaIfCondBranch>(cond_branches),
            .else_branch = else_branch,
        }
    );
}

sir::MetaForStmt *SIRGenerator::generate_meta_for_stmt(ASTNode *node, MetaBlockKind kind) {
    ASTNode *name_node = node->first_child;
    ASTNode *range_node = name_node->next_sibling;
    ASTNode *block_node = range_node->next_sibling;

    return create(
        sir::MetaForStmt{
            .ast_node = node,
            .local = generate_local(name_node, nullptr, nullptr),
            .range = generate_expr(range_node),
            .block = generate_meta_block(block_node, kind),
            .generic_param = nullptr,
        }
    );
}

sir::Stmt SIRGenerator::generate_error_stmt(ASTNode *node) {
    return create(
        sir::Error{
            .ast_node = node,
        }
    );
}

sir::Expr SIRGenerator::generate_expr(ASTNode *node) {
    switch (node->type) {
        case AST_INT_LITERAL: return generate_int_literal(node);
        case AST_FP_LITERAL: return generate_fp_literal(node);
        case AST_FALSE_LITERAL: return generate_bool_literal(node, false);
        case AST_TRUE_LITERAL: return generate_bool_literal(node, true);
        case AST_CHAR_LITERAL: return generate_char_literal(node);
        case AST_NULL_LITERAL: return generate_null_literal(node);
        case AST_NONE_LITERAL: return generate_none_literal(node);
        case AST_UNDEFINED_LITERAL: return generate_undefined_literal(node);
        case AST_ARRAY_LITERAL: return generate_array_literal(node);
        case AST_STRING_LITERAL: return generate_string_literal(node);
        case AST_STRUCT_LITERAL: return generate_struct_literal(node);
        case AST_TYPELESS_STRUCT_LITERAL: return generate_typeless_struct_literal(node);
        case AST_MAP_LITERAL: return generate_map_literal(node);
        case AST_CLOSURE_LITERAL: return generate_closure_literal(node);
        case AST_IDENTIFIER: return generate_ident_expr(node);
        case AST_SELF: return generate_self(node);
        case AST_SELF_TYPE: return generate_self_type(node);
        case AST_ADD_EXPR: return generate_binary_expr(node, sir::BinaryOp::ADD);
        case AST_SUB_EXPR: return generate_binary_expr(node, sir::BinaryOp::SUB);
        case AST_MUL_EXPR: return generate_binary_expr(node, sir::BinaryOp::MUL);
        case AST_DIV_EXPR: return generate_binary_expr(node, sir::BinaryOp::DIV);
        case AST_MOD_EXPR: return generate_binary_expr(node, sir::BinaryOp::MOD);
        case AST_BIT_AND_EXPR: return generate_binary_expr(node, sir::BinaryOp::BIT_AND);
        case AST_BIT_OR_EXPR: return generate_binary_expr(node, sir::BinaryOp::BIT_OR);
        case AST_BIT_XOR_EXPR: return generate_binary_expr(node, sir::BinaryOp::BIT_XOR);
        case AST_SHL_EXPR: return generate_binary_expr(node, sir::BinaryOp::SHL);
        case AST_SHR_EXPR: return generate_binary_expr(node, sir::BinaryOp::SHR);
        case AST_EQ_EXPR: return generate_binary_expr(node, sir::BinaryOp::EQ);
        case AST_NE_EXPR: return generate_binary_expr(node, sir::BinaryOp::NE);
        case AST_GT_EXPR: return generate_binary_expr(node, sir::BinaryOp::GT);
        case AST_LT_EXPR: return generate_binary_expr(node, sir::BinaryOp::LT);
        case AST_GE_EXPR: return generate_binary_expr(node, sir::BinaryOp::GE);
        case AST_LE_EXPR: return generate_binary_expr(node, sir::BinaryOp::LE);
        case AST_AND_EXPR: return generate_binary_expr(node, sir::BinaryOp::AND);
        case AST_OR_EXPR: return generate_binary_expr(node, sir::BinaryOp::OR);
        case AST_NEG_EXPR: return generate_unary_expr(node, sir::UnaryOp::NEG);
        case AST_BIT_NOT_EXPR: return generate_unary_expr(node, sir::UnaryOp::BIT_NOT);
        case AST_ADDR_EXPR: return generate_unary_expr(node, sir::UnaryOp::ADDR);
        case AST_STAR_EXPR: return generate_star_expr(node);
        case AST_NOT_EXPR: return generate_unary_expr(node, sir::UnaryOp::NOT);
        case AST_REF_EXPR: return generate_unary_expr(node, sir::UnaryOp::REF);
        case AST_REF_MUT_EXPR: return generate_unary_expr(node, sir::UnaryOp::REF_MUT);
        case AST_SHARE_EXPR: return generate_unary_expr(node, sir::UnaryOp::SHARE);
        case AST_CAST_EXPR: return generate_cast_expr(node);
        case AST_CALL_EXPR: return generate_call_expr(node);
        case AST_DOT_EXPR: return generate_dot_expr(node);
        case AST_IMPLICIT_DOT_EXPR: return generate_implicit_dot_expr(node);
        case AST_BRACKET_EXPR: return generate_bracket_expr(node);
        case AST_RANGE_EXPR: return generate_range_expr(node);
        case AST_TYPE_CHECK_EXPR: return generate_type_check_expr(node);
        case AST_IF_EXPR: return generate_if_expr(node);
        case AST_RETURN_EXPR: return generate_return_expr(node);
        case AST_TRY_EXPR: return generate_try_expr(node);
        case AST_TUPLE_EXPR: return generate_tuple_expr(node);
        case AST_I8: return generate_primitive_type(node, sir::Primitive::I8);
        case AST_I16: return generate_primitive_type(node, sir::Primitive::I16);
        case AST_I32: return generate_primitive_type(node, sir::Primitive::I32);
        case AST_I64: return generate_primitive_type(node, sir::Primitive::I64);
        case AST_U8: return generate_primitive_type(node, sir::Primitive::U8);
        case AST_U16: return generate_primitive_type(node, sir::Primitive::U16);
        case AST_U32: return generate_primitive_type(node, sir::Primitive::U32);
        case AST_U64: return generate_primitive_type(node, sir::Primitive::U64);
        case AST_F32: return generate_primitive_type(node, sir::Primitive::F32);
        case AST_F64: return generate_primitive_type(node, sir::Primitive::F64);
        case AST_USIZE: return generate_primitive_type(node, sir::Primitive::USIZE);
        case AST_BOOL: return generate_primitive_type(node, sir::Primitive::BOOL);
        case AST_CHAR: return generate_primitive_type(node, sir::Primitive::CHAR);
        case AST_ADDR: return generate_primitive_type(node, sir::Primitive::ADDR);
        case AST_VOID: return generate_primitive_type(node, sir::Primitive::VOID);
        case AST_STATIC_ARRAY_TYPE: return generate_static_array_type(node);
        case AST_FUNC_TYPE: return generate_func_type(node);
        case AST_OPTIONAL_TYPE: return generate_optional_type(node);
        case AST_RESULT_TYPE: return generate_result_type(node);
        case AST_CLOSURE_TYPE: return generate_closure_type(node);
        case AST_META_ACCESS: return generate_meta_access(node);
        case AST_PAREN_EXPR: return generate_expr(node->first_child);
        case AST_COMPLETION_TOKEN: return generate_completion_token(node);
        default: return generate_error_expr(node);
    }
}

sir::IntLiteral *SIRGenerator::generate_int_literal(ASTNode *node) {
    return create(
        sir::IntLiteral{
            .ast_node = node,
            .type = nullptr,
            .value = LargeInt(node->value),
        }
    );
}

sir::FPLiteral *SIRGenerator::generate_fp_literal(ASTNode *node) {
    return create(
        sir::FPLiteral{
            .ast_node = node,
            .type = nullptr,
            .value = std::stod(std::string{node->value}),
        }
    );
}

sir::Expr SIRGenerator::generate_bool_literal(ASTNode *node, bool value) {
    return create(
        sir::BoolLiteral{
            .ast_node = node,
            .type = nullptr,
            .value = value,
        }
    );
}

sir::Expr SIRGenerator::generate_char_literal(ASTNode *node) {
    std::string string = escaped_string::decode(node->value).value();
    std::optional<unsigned> value = unicode::decode_utf8(string);
    ASSERT(value);

    return create(
        sir::CharLiteral{
            .ast_node = node,
            .type = nullptr,
            .value = *value,
        }
    );
}

sir::Expr SIRGenerator::generate_null_literal(ASTNode *node) {
    return create(
        sir::NullLiteral{
            .ast_node = node,
            .type = nullptr,
        }
    );
}

sir::Expr SIRGenerator::generate_none_literal(ASTNode *node) {
    return create(
        sir::NoneLiteral{
            .ast_node = node,
            .type = nullptr,
        }
    );
}

sir::Expr SIRGenerator::generate_undefined_literal(ASTNode *node) {
    return create(
        sir::UndefinedLiteral{
            .ast_node = node,
            .type = nullptr,
        }
    );
}

sir::Expr SIRGenerator::generate_array_literal(ASTNode *node) {
    std::span<sir::Expr> values = cur_sir_mod->allocate_array<sir::Expr>(node->num_children());
    unsigned index = 0;

    for (ASTNode *child = node->first_child; child; child = child->next_sibling) {
        values[index] = generate_expr(child);
        index += 1;
    }

    return create(
        sir::ArrayLiteral{
            .ast_node = node,
            .type = nullptr,
            .values = values,
        }
    );
}

sir::Expr SIRGenerator::generate_string_literal(ASTNode *node) {
    std::string value = escaped_string::decode(node->value).value();

    return create(
        sir::StringLiteral{
            .ast_node = node,
            .type = nullptr,
            .value = create_string(value),
        }
    );
}

sir::Expr SIRGenerator::generate_struct_literal(ASTNode *node) {
    ASTNode *name_node = node->first_child;
    ASTNode *entries_node = name_node->next_sibling;

    return create(
        sir::StructLiteral{
            .ast_node = node,
            .type = generate_expr(name_node),
            .entries = generate_struct_literal_entries(entries_node),
        }
    );
}

sir::Expr SIRGenerator::generate_typeless_struct_literal(ASTNode *node) {
    ASTNode *entries_node = node->first_child;

    return create(
        sir::StructLiteral{
            .ast_node = node,
            .type = nullptr,
            .entries = generate_struct_literal_entries(entries_node),
        }
    );
}

sir::Expr SIRGenerator::generate_map_literal(ASTNode *node) {
    return create(
        sir::MapLiteral{
            .ast_node = node,
            .type = nullptr,
            .entries = generate_map_literal_entries(node),
        }
    );
}

sir::Expr SIRGenerator::generate_closure_literal(ASTNode *node) {
    ASTNode *params_node = node->first_child;
    ASTNode *return_type_node = params_node->next_sibling;
    ASTNode *block_node = return_type_node->next_sibling;

    return cur_sir_mod->create(
        sir::ClosureLiteral{
            .ast_node = node,
            .type = nullptr,
            .func_type = generate_func_type(params_node, return_type_node),
            .block = create(generate_block(block_node)),
        }
    );
}

sir::Expr SIRGenerator::generate_ident_expr(ASTNode *node) {
    return create(
        sir::IdentExpr{
            .ast_node = node,
            .value = create_string(node->value),
        }
    );
}

sir::Expr SIRGenerator::generate_self(ASTNode *node) {
    return create(
        sir::IdentExpr{
            .ast_node = node,
            .value = "self",
        }
    );
}

sir::Expr SIRGenerator::generate_self_type(ASTNode *node) {
    return create(
        sir::PseudoType{
            .ast_node = node,
            .kind = sir::PseudoTypeKind::SELF_TYPE,
        }
    );
}

sir::Expr SIRGenerator::generate_binary_expr(ASTNode *node, sir::BinaryOp op) {
    ASTNode *lhs_node = node->first_child;
    ASTNode *rhs_node = lhs_node->next_sibling;

    return create(
        sir::BinaryExpr{
            .ast_node = node,
            .type = nullptr,
            .op = op,
            .lhs = generate_expr(lhs_node),
            .rhs = generate_expr(rhs_node),
        }
    );
}

sir::Expr SIRGenerator::generate_unary_expr(ASTNode *node, sir::UnaryOp op) {
    ASTNode *value_node = node->first_child;

    // HACK: Move this into the expr analyzer.
    if (op == sir::UnaryOp::NEG) {
        if (value_node->type == AST_INT_LITERAL) {
            sir::IntLiteral *literal = generate_int_literal(value_node);
            literal->ast_node = node;
            literal->value = -literal->value;
            return literal;
        } else if (value_node->type == AST_FP_LITERAL) {
            sir::FPLiteral *literal = generate_fp_literal(value_node);
            literal->ast_node = node;
            literal->value = -literal->value;
            return literal;
        }
    }

    return create(
        sir::UnaryExpr{
            .ast_node = node,
            .type = nullptr,
            .op = op,
            .value = generate_expr(value_node),
        }
    );
}

sir::Expr SIRGenerator::generate_cast_expr(ASTNode *node) {
    ASTNode *value_node = node->first_child;
    ASTNode *type_node = value_node->next_sibling;

    return create(
        sir::CastExpr{
            .ast_node = node,
            .type = generate_expr(type_node),
            .value = generate_expr(value_node),
        }
    );
}

sir::Expr SIRGenerator::generate_call_expr(ASTNode *node) {
    ASTNode *callee_node = node->first_child;
    ASTNode *args_node = callee_node->next_sibling;

    sir::Expr callee = generate_expr(callee_node);
    std::span<sir::Expr> args = generate_expr_span(args_node);

    if (callee.is<sir::MetaFieldExpr>()) {
        return create(
            sir::MetaCallExpr{
                .ast_node = node,
                .type = nullptr,
                .callee = callee,
                .args = args,
            }
        );
    } else {
        return create(
            sir::CallExpr{
                .ast_node = node,
                .callee = callee,
                .args = args,
            }
        );
    }
}

sir::Expr SIRGenerator::generate_dot_expr(ASTNode *node) {
    ASTNode *lhs_node = node->first_child;
    ASTNode *rhs_node = lhs_node->next_sibling;

    sir::Expr lhs = generate_expr(lhs_node);
    sir::Ident rhs;

    if (rhs_node->type == AST_IDENTIFIER) {
        rhs = generate_ident(rhs_node);
    } else if (rhs_node->type == AST_INT_LITERAL) {
        rhs = sir::Ident{
            .ast_node = rhs_node,
            .value = create_string(rhs_node->value),
        };
    } else if (rhs_node->type == AST_COMPLETION_TOKEN) {
        rhs = sir::Ident{
            .ast_node = rhs_node,
            .value = sir::COMPLETION_TOKEN_VALUE,
        };
    } else if (rhs_node->type == AST_ERROR) {
        rhs = sir::Ident{
            .ast_node = rhs_node,
            .value = sir::ERROR_TOKEN_VALUE,
        };
    } else if (rhs_node->type == AST_SELF) {
        rhs = sir::Ident{
            .ast_node = nullptr,
            .value = sir::ERROR_TOKEN_VALUE,
        };
    } else {
        // TODO: Proper error message

        rhs = sir::Ident{
            .ast_node = nullptr,
            .value = "[error]",
        };
    }

    if (lhs.is<sir::MetaAccess>()) {
        return create(
            sir::MetaFieldExpr{
                .ast_node = node,
                .type = nullptr,
                .base = lhs,
                .field = rhs,
            }
        );
    } else {
        return create(
            sir::DotExpr{
                .ast_node = node,
                .lhs = lhs,
                .rhs = rhs,
            }
        );
    }
}

sir::Expr SIRGenerator::generate_implicit_dot_expr(ASTNode *node) {
    ASTNode *rhs_node = node->first_child;

    sir::Ident rhs;

    if (rhs_node->type == AST_IDENTIFIER) {
        rhs = generate_ident(rhs_node);
    } else if (rhs_node->type == AST_COMPLETION_TOKEN) {
        rhs = {
            .ast_node = rhs_node,
            .value = sir::COMPLETION_TOKEN_VALUE,
        };
    } else if (rhs_node->type == AST_ERROR) {
        rhs = sir::Ident{
            .ast_node = rhs_node,
            .value = sir::ERROR_TOKEN_VALUE,
        };
    } else {
        // TODO: Proper error message

        rhs = sir::Ident{.ast_node = nullptr, .value = "[error]"};
    }

    return create(
        sir::DotExpr{
            .ast_node = node,
            .lhs = nullptr,
            .rhs = rhs,
        }
    );
}

sir::Expr SIRGenerator::generate_bracket_expr(ASTNode *node) {
    ASTNode *lhs_node = node->first_child;
    ASTNode *rhs_node = lhs_node->next_sibling;

    return create(
        sir::BracketExpr{
            .ast_node = node,
            .lhs = generate_expr(lhs_node),
            .rhs = generate_expr_span(rhs_node),
        }
    );
}

sir::Expr SIRGenerator::generate_range_expr(ASTNode *node) {
    ASTNode *lhs_node = node->first_child;
    ASTNode *rhs_node = lhs_node->next_sibling;

    return create(
        sir::RangeExpr{
            .ast_node = node,
            .lhs = generate_expr(lhs_node),
            .rhs = generate_expr(rhs_node),
        }
    );
}

sir::Expr SIRGenerator::generate_if_expr(ASTNode *node) {
    std::vector<sir::IfCondBranch> cond_branches;
    std::optional<sir::IfElseBranch> else_branch;

    for (ASTNode *child = node->first_child; child; child = child->next_sibling) {
        if (child->type == AST_IF_BRANCH || child->type == AST_ELSE_IF_BRANCH) {
            ASTNode *condition_node = child->first_child;
            ASTNode *block_node = condition_node->next_sibling;

            cond_branches.push_back({
                .ast_node = child,
                .condition = generate_expr(condition_node),
                .block = create(generate_block(block_node)),
            });
        } else if (child->type == AST_ELSE_BRANCH) {
            ASTNode *block_node = child->first_child;

            else_branch = sir::IfElseBranch{
                .ast_node = child,
                .block = create(generate_block(block_node)),
            };
        } else {
            ASSERT_UNREACHABLE;
        }
    }

    return create(
        sir::IfExpr{
            .ast_node = node,
            .type = nullptr,
            .cond_branches = create_array<sir::IfCondBranch>(cond_branches),
            .else_branch = else_branch,
        }
    );
}

sir::Expr SIRGenerator::generate_return_expr(ASTNode *node) {
    ASTNode *value_node = node->first_child;

    return create(
        sir::ReturnExpr{
            .ast_node = node,
            .type = nullptr,
            .value = value_node ? generate_expr(value_node) : nullptr,
        }
    );
}

sir::Expr SIRGenerator::generate_try_expr(ASTNode *node) {
    ASTNode *value_node = node->first_child;
    ASTNode *error_node = value_node->next_sibling;

    std::optional<sir::TryExceptBranch> except_branch;
    std::optional<sir::TryElseBranch> else_branch;

    if (error_node) {
        if (error_node->type == AST_TRY_EXCEPT_BRANCH) {
            ASTNode *name_node = error_node->first_child;
            ASTNode *block_node = name_node->next_sibling;

            except_branch = sir::TryExceptBranch{
                .ast_node = error_node,
                .local = generate_local(name_node, nullptr, nullptr),
                .block = create(generate_block(block_node)),
            };
        } else if (error_node->type == AST_TRY_ELSE_BRANCH) {
            ASTNode *block_node = error_node->first_child;

            else_branch = sir::TryElseBranch{
                .ast_node = error_node,
                .block = create(generate_block(block_node)),
            };
        } else {
            ASSERT_UNREACHABLE;
        }
    }

    return create(
        sir::TryExpr{
            .ast_node = node,
            .type = nullptr,
            .value = generate_expr(value_node),
            .except_branch = except_branch,
            .else_branch = else_branch,
            .return_type = nullptr,
        }
    );
}

sir::Expr SIRGenerator::generate_tuple_expr(ASTNode *node) {
    return create(
        sir::TupleExpr{
            .ast_node = node,
            .type = nullptr,
            .exprs = generate_expr_span(node),
        }
    );
}

sir::Expr SIRGenerator::generate_star_expr(ASTNode *node) {
    ASTNode *value_node = node->first_child;

    return create(
        sir::StarExpr{
            .ast_node = node,
            .value = generate_expr(value_node),
        }
    );
}

sir::Expr SIRGenerator::generate_type_check_expr(ASTNode *node) {
    ASTNode *type_node = node->first_child;
    ASTNode *constraint_type = type_node->next_sibling;

    return create(
        sir::TypeCheckExpr{
            .ast_node = nullptr,
            .type = nullptr,
            .type_to_check = generate_expr(type_node),
            .constraint = generate_expr(constraint_type),
        }
    );
}

sir::Expr SIRGenerator::generate_primitive_type(ASTNode *node, sir::Primitive primitive) {
    return create(
        sir::PrimitiveType{
            .ast_node = node,
            .primitive = primitive,
        }
    );
}

sir::Expr SIRGenerator::generate_static_array_type(ASTNode *node) {
    ASTNode *base_type_node = node->first_child;
    ASTNode *length_node = base_type_node->next_sibling;

    return create(
        sir::StaticArrayType{
            .ast_node = node,
            .base_type = generate_expr(base_type_node),
            .length = generate_expr(length_node),
        }
    );
}

sir::Expr SIRGenerator::generate_func_type(ASTNode *node) {
    ASTNode *params_node = node->first_child;
    ASTNode *return_type_node = params_node->next_sibling;

    return create(generate_func_type(params_node, return_type_node));
}

sir::Expr SIRGenerator::generate_optional_type(ASTNode *node) {
    ASTNode *base_type_node = node->first_child;

    return create(
        sir::OptionalType{
            .ast_node = node,
            .base_type = generate_expr(base_type_node),
        }
    );
}

sir::Expr SIRGenerator::generate_result_type(ASTNode *node) {
    ASTNode *value_type_node = node->first_child;
    ASTNode *error_type_node = value_type_node->next_sibling;

    return create(
        sir::ResultType{
            .ast_node = node,
            .value_type = generate_expr(value_type_node),
            .error_type = generate_expr(error_type_node),
        }
    );
}

sir::Expr SIRGenerator::generate_closure_type(ASTNode *node) {
    ASTNode *params_node = node->first_child;
    ASTNode *return_type_node = params_node->next_sibling;

    return create(
        sir::ClosureType{
            .ast_node = nullptr,
            .func_type = generate_func_type(params_node, return_type_node),
            .underlying_struct = nullptr,
        }
    );
}

sir::Expr SIRGenerator::generate_meta_access(ASTNode *node) {
    ASTNode *expr_node = node->first_child;

    return create(
        sir::MetaAccess{
            .ast_node = node,
            .expr = generate_expr(expr_node),
        }
    );
}

sir::Expr SIRGenerator::generate_error_expr(ASTNode *node) {
    return create(
        sir::Error{
            .ast_node = node,
        }
    );
}

sir::FuncType SIRGenerator::generate_func_type(ASTNode *params_node, ASTNode *return_node) {
    std::span<sir::Param> sir_params = allocate_array<sir::Param>(params_node->num_children());
    unsigned index = 0;

    for (ASTNode *child = params_node->first_child; child; child = child->next_sibling) {
        sir_params[index] = generate_param(child);
        index += 1;
    }

    sir::Expr return_type;

    if (return_node->type == AST_EMPTY) {
        return_type = create(
            sir::PrimitiveType{
                .ast_node = nullptr,
                .primitive = sir::Primitive::VOID,
            }
        );
    } else if (return_node->type == AST_REF_RETURN) {
        return_type = create(
            sir::ReferenceType{
                .ast_node = return_node,
                .mut = false,
                .base_type = generate_expr(return_node->first_child),
            }
        );
    } else if (return_node->type == AST_REF_MUT_RETURN) {
        return_type = create(
            sir::ReferenceType{
                .ast_node = return_node,
                .mut = true,
                .base_type = generate_expr(return_node->first_child),
            }
        );
    } else {
        return_type = generate_expr(return_node);
    }

    return {
        .params = sir_params,
        .return_type = return_type,
    };
}

sir::Param SIRGenerator::generate_param(ASTNode *node) {
    sir::Attributes *attrs = nullptr;

    if (node->type == AST_ATTRIBUTE_WRAPPER) {
        ASTNode *attrs_node = node->first_child;
        node = attrs_node->next_sibling;

        attrs = generate_attrs(attrs_node);
    }

    ASTNode *name_node = node->first_child;

    if (name_node->type == AST_IDENTIFIER) {
        ASTNode *type_node = name_node->next_sibling;
        sir::Expr sir_type = generate_expr(type_node);

        if (node->type == AST_REF_PARAM) {
            sir_type = create(
                sir::ReferenceType{
                    .ast_node = type_node,
                    .mut = false,
                    .base_type = sir_type,
                }
            );
        } else if (node->type == AST_REF_MUT_PARAM) {
            sir_type = create(
                sir::ReferenceType{
                    .ast_node = type_node,
                    .mut = true,
                    .base_type = sir_type,
                }
            );
        } else {
            ASSERT(node->type == AST_PARAM);
        }

        return sir::Param{
            .ast_node = node,
            .name = generate_ident(name_node),
            .type = sir_type,
            .attrs = attrs,
        };
    } else if (name_node->type == AST_SELF) {
        sir::Ident sir_ident{
            .ast_node = nullptr,
            .value = "self",
        };

        if (node->type == AST_MOVE_PARAM) {
            if (!attrs) {
                attrs = create<sir::Attributes>({});
            }

            attrs->byval = true;

            return sir::Param{
                .ast_node = node,
                .name = sir_ident,
                .type = nullptr,
                .attrs = attrs,
            };
        }

        ASSERT(node->type == AST_REF_PARAM || node->type == AST_REF_MUT_PARAM);

        sir::Expr sir_type = create(
            sir::ReferenceType{
                .ast_node = node,
                .mut = node->type == AST_REF_MUT_PARAM,
                .base_type = nullptr,
            }
        );

        return sir::Param{
            .ast_node = node,
            .name = sir_ident,
            .type = sir_type,
            .attrs = attrs,
        };
    } else if (name_node->type == AST_EMPTY) {
        ASTNode *type_node = name_node->next_sibling;

        return sir::Param{
            .ast_node = node,
            .name =
                sir::Ident{
                    .ast_node = nullptr,
                    .value = "",
                },
            .type = generate_expr(type_node),
            .attrs = attrs,
        };
    } else {
        ASSERT_UNREACHABLE;
    };
}

std::span<sir::GenericParam *> SIRGenerator::generate_generic_param_list(ASTNode *node) {
    std::span<sir::GenericParam *> inherited_params = get_scope().generic_params;

    unsigned num_params = inherited_params.size() + node->num_children();
    std::span<sir::GenericParam *> sir_generic_params = allocate_array<sir::GenericParam *>(num_params);

    for (unsigned i = 0; i < inherited_params.size(); i++) {
        sir_generic_params[i] = inherited_params[i];
    }

    unsigned param_index = 0;

    for (ASTNode *child = node->first_child; child; child = child->next_sibling) {
        ASTNode *name_node = child->first_child;
        ASTNode *kind_node = name_node->next_sibling;

        sir::GenericParamKind kind = sir::GenericParamKind::TYPE;
        sir::Expr constraint = nullptr;

        if (kind_node && kind_node->type == AST_PARAM_SEQUENCE_TYPE) {
            kind = sir::GenericParamKind::SEQUENCE;
        }

        sir_generic_params[inherited_params.size() + param_index] = create(
            sir::GenericParam{
                .ast_node = child,
                .ident = generate_ident(name_node),
                .kind = kind,
                .constraint = generate_type_constraint(kind_node),
            }
        );

        param_index += 1;
    }

    return sir_generic_params;
}

sir::TypeConstraint SIRGenerator::generate_type_constraint(ASTNode *node) {
    if (!node || node->type == AST_PARAM_SEQUENCE_TYPE) {
        return sir::TypeConstraint{.components{}};
    }

    sir::TypeConstraint::Kind kind;

    switch (node->type) {
        case AST_TYPE_CONSTRAINT_INTERSECTION: kind = sir::TypeConstraint::Kind::INTERSECTION; break;
        case AST_TYPE_CONSTRAINT_UNION: kind = sir::TypeConstraint::Kind::UNION; break;
        default: ASSERT_UNREACHABLE;
    }

    std::span<sir::Expr> sir_components = allocate_array<sir::Expr>(node->num_children());
    unsigned component_index = 0;

    for (ASTNode *child = node->first_child; child; child = child->next_sibling) {
        sir_components[component_index] = generate_expr(child);
        component_index += 1;
    }

    return sir::TypeConstraint{
        .kind = kind,
        .components = sir_components,
    };
}

sir::Local SIRGenerator::generate_local(ASTNode *ident_node, ASTNode *type_node, sir::Attributes *attrs) {
    return sir::Local{
        .name = generate_ident(ident_node),
        .type = type_node ? generate_expr(type_node) : nullptr,
        .attrs = attrs,
    };
}

std::vector<sir::Expr> SIRGenerator::generate_expr_list(ASTNode *node) {
    std::vector<sir::Expr> exprs(node->num_children());
    unsigned index = 0;

    for (ASTNode *child = node->first_child; child; child = child->next_sibling) {
        exprs[index] = generate_expr(child);
        index += 1;
    }

    return exprs;
}

std::span<sir::Expr> SIRGenerator::generate_expr_span(ASTNode *node) {
    std::span<sir::Expr> exprs = cur_sir_mod->allocate_array<sir::Expr>(node->num_children());
    unsigned index = 0;

    for (ASTNode *child = node->first_child; child; child = child->next_sibling) {
        exprs[index] = generate_expr(child);
        index += 1;
    }

    return exprs;
}

std::span<sir::StructLiteralEntry> SIRGenerator::generate_struct_literal_entries(ASTNode *node) {
    std::span<sir::StructLiteralEntry> entries = allocate_array<sir::StructLiteralEntry>(node->num_children());
    unsigned index = 0;

    for (ASTNode *child = node->first_child; child; child = child->next_sibling) {
        if (child->type == AST_COMPLETION_TOKEN) {
            entries[index] = sir::StructLiteralEntry{
                .ident{
                    .ast_node = child,
                    .value = sir::COMPLETION_TOKEN_VALUE,
                },
                .value = create(
                    sir::Error{
                        .ast_node = child,
                    }
                ),
                .field = nullptr,
            };

            continue;
        } else if (child->type == AST_ERROR) {
            entries[index] = sir::StructLiteralEntry{
                .ident{.ast_node = nullptr, .value = sir::ERROR_TOKEN_VALUE},
                .value = create(
                    sir::Error{
                        .ast_node = nullptr,
                    }
                ),
                .field = nullptr,
            };

            continue;
        }

        ASTNode *name_node = child->first_child;
        ASTNode *value_node = name_node->next_sibling;

        entries[index] = sir::StructLiteralEntry{
            .ident = generate_ident(name_node),
            .value = value_node ? generate_expr(value_node) : generate_expr(name_node),
            .field = nullptr,
        };

        index += 1;
    }

    return entries;
}

std::span<sir::MapLiteralEntry> SIRGenerator::generate_map_literal_entries(ASTNode *node) {
    std::span<sir::MapLiteralEntry> entries = allocate_array<sir::MapLiteralEntry>(node->num_children());
    unsigned index = 0;

    for (ASTNode *child = node->first_child; child; child = child->next_sibling) {
        ASTNode *key_node = child->first_child;
        ASTNode *value_node = key_node->next_sibling;

        entries[index] = sir::MapLiteralEntry{
            .key = generate_expr(key_node),
            .value = generate_expr(value_node),
        };

        index += 1;
    }

    return entries;
}

std::vector<sir::UnionCaseField> SIRGenerator::generate_union_case_fields(ASTNode *node) {
    std::vector<sir::UnionCaseField> fields(node->num_children());
    unsigned index = 0;

    for (ASTNode *child = node->first_child; child; child = child->next_sibling) {
        ASTNode *name_node = child->first_child;
        ASTNode *type_node = name_node->next_sibling;

        fields[index] = sir::UnionCaseField{
            .ast_node = child,
            .ident = generate_ident(name_node),
            .type = generate_expr(type_node),
        };

        index += 1;
    }

    return fields;
}

sir::Attributes *SIRGenerator::generate_attrs(ASTNode *node) {
    sir::Attributes sir_attrs;

    unsigned num_children = node->num_children();
    sir_attrs.raw_attrs = allocate_array<sir::RawAttribute>(num_children);

    unsigned index = 0;

    for (ASTNode *child = node->first_child; child; child = child->next_sibling) {
        if (child->type == AST_ATTRIBUTE_TAG) {
            sir_attrs.raw_attrs[index] = sir::RawAttribute{
                .ast_node = child,
                .name = child->value,
                .value = "",
            };
        } else if (child->type == AST_ATTRIBUTE_VALUE) {
            ASTNode *name_node = child->first_child;
            ASTNode *value_node = name_node->next_sibling;

            sir_attrs.raw_attrs[index] = sir::RawAttribute{
                .ast_node = child,
                .name = name_node->value,
                .value = value_node->value,
            };
        } else {
            sir_attrs.raw_attrs[index] = sir::RawAttribute{
                .ast_node = child,
                .name{""},
                .value{},
            };
        }

        index += 1;
    }

    return create(sir_attrs);
}

sir::IdentExpr *SIRGenerator::generate_completion_token(ASTNode *node) {
    return create(
        sir::IdentExpr{
            .ast_node = node,
            .value = sir::COMPLETION_TOKEN_VALUE,
        }
    );
}

sir::UseItem SIRGenerator::generate_use_item(ASTNode *node) {
    switch (node->type) {
        case AST_IDENTIFIER: return generate_use_ident(node);
        case AST_USE_REBIND: return generate_use_rebind(node);
        case AST_DOT_EXPR: return generate_use_dot_expr(node);
        case AST_USE_LIST: return generate_use_list(node);
        case AST_COMPLETION_TOKEN: return generate_use_completion_token(node);
        default: return generate_error_use_item(node);
    }
}

sir::UseItem SIRGenerator::generate_use_ident(ASTNode *node) {
    return create(
        sir::UseIdent{
            .ident = generate_ident(node),
            .symbol = nullptr,
            .stage = sir::SemaStage::NAME,
        }
    );
}

sir::UseItem SIRGenerator::generate_use_rebind(ASTNode *node) {
    ASTNode *target_name_node = node->first_child;
    ASTNode *local_name_node = target_name_node->next_sibling;

    return create(
        sir::UseRebind{
            .ast_node = node,
            .target_ident = generate_ident(target_name_node),
            .local_ident = generate_ident(local_name_node),
            .symbol = nullptr,
            .stage = sir::SemaStage::NAME,
        }
    );
}

sir::UseItem SIRGenerator::generate_use_dot_expr(ASTNode *node) {
    ASTNode *lhs_node = node->first_child;
    ASTNode *rhs_node = lhs_node->next_sibling;

    return create(
        sir::UseDotExpr{
            .ast_node = node,
            .lhs = generate_use_item(lhs_node),
            .rhs = generate_use_item(rhs_node),
        }
    );
}

sir::UseItem SIRGenerator::generate_use_list(ASTNode *node) {
    std::span<sir::UseItem> items = allocate_array<sir::UseItem>(node->num_children());
    unsigned index = 0;

    for (ASTNode *child = node->first_child; child; child = child->next_sibling) {
        items[index] = generate_use_item(child);
        index += 1;
    }

    return create(
        sir::UseList{
            .ast_node = node,
            .items = items,
        }
    );
}

sir::UseItem SIRGenerator::generate_use_completion_token(ASTNode *node) {
    return create(
        sir::UseIdent{
            .ident{
                .ast_node = node,
                .value = sir::COMPLETION_TOKEN_VALUE,
            },
            .symbol = nullptr,
        }
    );
}

sir::UseItem SIRGenerator::generate_error_use_item(ASTNode *node) {
    return create(
        sir::Error{
            .ast_node = node,
        }
    );
}

} // namespace banjo
