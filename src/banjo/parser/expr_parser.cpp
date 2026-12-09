#include "expr_parser.hpp"

#include "banjo/ast/ast_node.hpp"
#include "banjo/lexer/token.hpp"
#include "banjo/parser/node_builder.hpp"
#include "banjo/source/text_range.hpp"
#include "banjo/utils/escaped_string.hpp"
#include "banjo/utils/macros.hpp"
#include "banjo/utils/unicode.hpp"
#include "banjo/utils/utils.hpp"

#include <optional>

namespace banjo {

ExprParser::ExprParser(Parser &parser, bool allow_struct_literals /* = false */)
  : parser(parser),
    stream(parser.stream),
    allow_struct_literals(allow_struct_literals) {}

ParseResult ExprParser::parse() {
    return parse_range_level();
}

ParseResult ExprParser::parse_type() {
    type_expected = true;
    return parse_result_level();
}

ParseResult ExprParser::parse_range_level() {
    return parse_level(&ExprParser::parse_or_level, [](TokenType type) {
        return type == TKN_DOT_DOT ? AST_RANGE_EXPR : AST_INVALID;
    });
}

ParseResult ExprParser::parse_or_level() {
    return parse_level(&ExprParser::parse_and_level, [](TokenType type) {
        return type == TKN_OR_OR ? AST_OR_EXPR : AST_INVALID;
    });
}

ParseResult ExprParser::parse_and_level() {
    return parse_level(&ExprParser::parse_cmp_level, [](TokenType type) {
        return type == TKN_AND_AND ? AST_AND_EXPR : AST_INVALID;
    });
}

ParseResult ExprParser::parse_cmp_level() {
    return parse_level(&ExprParser::parse_bit_or_level, [](TokenType type) {
        switch (type) {
            case TKN_EQ_EQ: return AST_EQ_EXPR;
            case TKN_NE: return AST_NE_EXPR;
            case TKN_GT: return AST_GT_EXPR;
            case TKN_LT: return AST_LT_EXPR;
            case TKN_GE: return AST_GE_EXPR;
            case TKN_LE: return AST_LE_EXPR;
            default: return AST_INVALID;
        }
    });
}

ParseResult ExprParser::parse_bit_or_level() {
    return parse_level(&ExprParser::parse_bit_xor_level, [](TokenType type) {
        return type == TKN_OR ? AST_BIT_OR_EXPR : AST_INVALID;
    });
}

ParseResult ExprParser::parse_bit_xor_level() {
    return parse_level(&ExprParser::parse_bit_and_level, [](TokenType type) {
        return type == TKN_CARET ? AST_BIT_XOR_EXPR : AST_INVALID;
    });
}

ParseResult ExprParser::parse_bit_and_level() {
    return parse_level(&ExprParser::parse_bit_shift_level, [](TokenType type) {
        return type == TKN_AND ? AST_BIT_AND_EXPR : AST_INVALID;
    });
}

ParseResult ExprParser::parse_bit_shift_level() {
    return parse_level(&ExprParser::parse_add_level, [](TokenType type) {
        switch (type) {
            case TKN_SHL: return AST_SHL_EXPR;
            case TKN_SHR: return AST_SHR_EXPR;
            default: return AST_INVALID;
        }
    });
}

ParseResult ExprParser::parse_add_level() {
    return parse_level(&ExprParser::parse_mul_level, [](TokenType type) {
        switch (type) {
            case TKN_PLUS: return AST_ADD_EXPR;
            case TKN_MINUS: return AST_SUB_EXPR;
            default: return AST_INVALID;
        }
    });
}

ParseResult ExprParser::parse_mul_level() {
    return parse_level(&ExprParser::parse_cast_level, [](TokenType type) {
        switch (type) {
            case TKN_STAR: return AST_MUL_EXPR;
            case TKN_SLASH: return AST_DIV_EXPR;
            case TKN_PERCENT: return AST_MOD_EXPR;
            default: return AST_INVALID;
        }
    });
}

ParseResult ExprParser::parse_cast_level() {
    return parse_level(&ExprParser::parse_result_level, [](TokenType type) {
        switch (type) {
            case TKN_AS: return AST_CAST_EXPR;
            case TKN_IS: return AST_TYPE_CHECK_EXPR;
            default: return AST_INVALID;
        }
    });
}

ParseResult ExprParser::parse_result_level() {
    ParseResult result = parse_try_level();
    if (!result.is_valid) {
        return result;
    }

    if (stream.get()->is(TKN_EXCEPT)) {
        NodeBuilder node = parser.build_node();
        node.append_child(result.node);
        node.consume(); // Consume 'except'

        result = parser.parse_type();
        if (!result.is_valid) {
            return node.build_error();
        }

        node.append_child(result.node);
        return node.build_with_inferred_range(AST_RESULT_TYPE);
    } else {
        return result;
    }
}

ParseResult ExprParser::parse_try_level() {
    if (stream.get()->is(TKN_TRY)) {
        NodeBuilder node = parser.build_node();
        node.consume(); // Consume 'try'

        ParseResult result = parse_try_level();
        node.append_child(result.node);

        if (!result.is_valid) {
            return node.build_error(AST_TRY_EXPR);
        }

        if (stream.get()->is(TKN_EXCEPT)) {
            NodeBuilder error_node = parser.build_node();
            error_node.consume(); // Consume 'except'

            if (stream.get()->is(TKN_IDENTIFIER)) {
                error_node.append_child(parser.consume_into_node(AST_IDENTIFIER));
            } else {
                parser.report_generator.report_err_expected_ident(parser.file, *stream.get());
                return node.build_error();
            }

            result = parser.parse_stmt_block();
            error_node.append_child(result.node);

            node.append_child(error_node.build(AST_TRY_EXCEPT_BRANCH));
        } else if (stream.get()->is(TKN_ELSE)) {
            NodeBuilder else_node = parser.build_node();
            else_node.consume(); // Consume 'else'

            result = parser.parse_stmt_block();
            else_node.append_child(result.node);

            node.append_child(else_node.build(AST_TRY_ELSE_BRANCH));
        }

        return node.build(AST_TRY_EXPR);
    } else {
        return parse_unary_level();
    }
}

ParseResult ExprParser::parse_unary_level() {
    Token *token = stream.get();

    ASTNodeType type;
    switch (token->type) {
        case TKN_MINUS: type = AST_NEG_EXPR; break;
        case TKN_TILDE: type = AST_BIT_NOT_EXPR; break;
        case TKN_AND: type = AST_ADDR_EXPR; break;
        case TKN_STAR: type = AST_STAR_EXPR; break;
        case TKN_NOT: type = AST_NOT_EXPR; break;
        case TKN_QUESTION: type = AST_OPTIONAL_TYPE; break;
        case TKN_DOT: type = AST_IMPLICIT_DOT_EXPR; break;
        case TKN_REF: type = AST_REF_EXPR; break;
        case TKN_SHARE: type = AST_SHARE_EXPR; break;
        default: return parse_post_operand();
    }

    NodeBuilder node = parser.build_node();
    node.consume(); // Consume operator

    if (type == AST_REF_EXPR && stream.get()->is(TKN_MUT)) {
        node.consume();
        type = AST_REF_MUT_EXPR;
    }

    ParseResult result = parse_unary_level();
    node.append_child(result.node);
    return {node.build(type), result.is_valid};
}

ParseResult ExprParser::parse_post_operand() {
    ParseResult result = parse_operand();
    ASTNode *current_node = result.node;

    if (!result.is_valid) {
        return result;
    }

    while (true) {
        ParseResult result;

        if (stream.get()->is(TKN_DOT)) result = parse_dot_expr(current_node);
        else if (stream.get()->is(TKN_LPAREN)) result = parse_call_expr(current_node);
        else if (stream.get()->is(TKN_LBRACKET)) result = parse_bracket_expr(current_node);
        else if (stream.get()->is(TKN_LBRACE) && allow_struct_literals) result = parse_struct_literal(current_node);
        else break;

        current_node = result.node;

        if (!result.is_valid) {
            return {current_node, false};
        }
    }

    return current_node;
}

ParseResult ExprParser::parse_operand() {
    if (parser.is_at_completion_point()) {
        return parser.parse_completion_point();
    }

    switch (stream.get()->type) {
        case TKN_LITERAL: return parse_number_literal();
        case TKN_CHARACTER: return parse_char_literal();
        case TKN_IDENTIFIER: return parser.consume_into_node(AST_IDENTIFIER);
        case TKN_FALSE: return parser.consume_into_node(AST_FALSE_LITERAL);
        case TKN_TRUE: return parser.consume_into_node(AST_TRUE_LITERAL);
        case TKN_NULL: return parser.consume_into_node(AST_NULL_LITERAL);
        case TKN_NONE: return parser.consume_into_node(AST_NONE_LITERAL);
        case TKN_UNDEFINED: return parser.consume_into_node(AST_UNDEFINED_LITERAL);
        case TKN_STRING: return parse_string_literal();
        case TKN_LBRACKET: return parse_array_literal();
        case TKN_LPAREN: return parse_paren_expr();
        case TKN_LBRACE: return parse_anon_struct_literal();
        case TKN_OR: return parse_closure();
        case TKN_OR_OR: return parse_closure();
        case TKN_I8: return parser.consume_into_node(AST_I8);
        case TKN_I16: return parser.consume_into_node(AST_I16);
        case TKN_I32: return parser.consume_into_node(AST_I32);
        case TKN_I64: return parser.consume_into_node(AST_I64);
        case TKN_U8: return parser.consume_into_node(AST_U8);
        case TKN_U16: return parser.consume_into_node(AST_U16);
        case TKN_U32: return parser.consume_into_node(AST_U32);
        case TKN_U64: return parser.consume_into_node(AST_U64);
        case TKN_F32: return parser.consume_into_node(AST_F32);
        case TKN_F64: return parser.consume_into_node(AST_F64);
        case TKN_USIZE: return parser.consume_into_node(AST_USIZE);
        case TKN_BOOL: return parser.consume_into_node(AST_BOOL);
        case TKN_CHAR: return parser.consume_into_node(AST_CHAR);
        case TKN_ADDR: return parser.consume_into_node(AST_ADDR);
        case TKN_VOID: return parser.consume_into_node(AST_VOID);
        case TKN_FUNC: return parse_func_type();
        case TKN_SELF: return parse_self();
        case TKN_IF: return parse_if_expr();
        case TKN_RETURN: return parse_return_expr();
        case TKN_META: return parse_meta_expr();
        default: {
            parser.report_generator.report_err_unexpected_token(parser.file, *stream.get());
            ASTNode *node = parser.create_node(AST_ERROR, stream.previous()->range());
            return {node, false};
        }
    }
}

ParseResult ExprParser::parse_number_literal() {
    if (stream.get()->value.find('.') == std::string::npos) {
        return parse_int_literal();
    } else {
        return parse_fp_literal();
    }
}

ParseResult ExprParser::parse_int_literal() {
    std::string_view value = stream.get()->value;
    bool valid = true;

    unsigned base;

    if (value.starts_with("0x")) {
        base = 16;
        value = value.substr(2);
    } else if (value.starts_with("0b")) {
        base = 2;
        value = value.substr(2);
    } else if (value.starts_with("0o")) {
        base = 8;
        value = value.substr(2);
    } else {
        base = 10;
    }

    while (value.size() > 1 && value[0] == '0') {
        value = value.substr(1);
    }

    if (value.size() == 0) {
        parser.report_generator.report_err_invalid_int_literal(parser.file, *stream.get());
        valid = false;
    }

    for (unsigned i = 0; i < value.size(); i++) {
        if (!is_hex_digit(value[i]) || hex_digit_value(value[i]) >= base) {
            parser.report_generator.report_err_invalid_int_literal(parser.file, *stream.get());
            valid = false;
            break;
        }
    }

    if (valid && !validate_integer_range(value, base)) {
        parser.report_generator.report_err_int_literal_too_large(parser.file, *stream.get());
        valid = false;
    }

    ASTNode *node = parser.consume_into_node(AST_INT_LITERAL);
    if (!valid) {
        node->value = "0";
    }

    return node;
}

ParseResult ExprParser::parse_fp_literal() {
    std::string_view value = stream.get()->value;
    bool valid = true;

    if (value[0] == '-') {
        value = value.substr(1);
    }

    bool dot_found = false;

    for (unsigned i = 0; i < value.size(); i++) {
        if (value[i] == '.') {
            if (!dot_found) {
                dot_found = true;
            } else {
                valid = false;
                break;
            }
        } else if (value[i] < '0' || value[i] > '9') {
            valid = false;
            break;
        }
    }

    if (!valid) {
        parser.report_generator.report_err_invalid_fp_literal(parser.file, *stream.get());
    }

    ASTNode *node = parser.consume_into_node(AST_FP_LITERAL);
    if (!valid) {
        node->value = "0.0";
    }

    return node;
}

ParseResult ExprParser::parse_char_literal() {
    Token *token = stream.consume();
    std::string_view value{token->value.substr(1, token->value.size() - 2)};
    bool valid = true;

    if (auto result = escaped_string::decode(value)) {
        if (std::optional<unsigned> length = unicode::validate_utf8(result.value())) {
            if (length != 1) {
                parser.report_generator.report_err_char_literal_length(parser.file, *token);
                valid = false;
            }
        } else {
            parser.report_generator.report_err_invalid_utf8_char(parser.file, *token);
            valid = false;
        }
    } else {
        TextPosition position = token->position + 1 + result.error();
        parser.report_generator.report_err_invalid_escape_sequence(parser.file, position);
        valid = false;
    }

    if (!valid) {
        value = "_";
    }

    ASTNode *node = parser.create_node(AST_CHAR_LITERAL, value, token->range());
    node->tokens = parser.mod->create_token_index(stream.get_position() - 1);
    return node;
}

ParseResult ExprParser::parse_string_literal() {
    Token *token = stream.consume();
    std::string_view value{token->value.substr(1, token->value.size() - 2)};
    bool valid = true;

    if (auto result = escaped_string::decode(value)) {
        if (!unicode::validate_utf8(result.value())) {
            parser.report_generator.report_err_invalid_utf8_string(parser.file, *token);
            valid = false;
        }
    } else {
        TextPosition position = token->position + 1 + result.error();
        parser.report_generator.report_err_invalid_escape_sequence(parser.file, position);
        valid = false;
    }

    if (!valid) {
        value = "_";
    }

    ASTNode *node = parser.create_node(AST_STRING_LITERAL, value, token->range());
    node->tokens = parser.mod->create_token_index(stream.get_position() - 1);
    return node;
}

ParseResult ExprParser::parse_array_literal() {
    ASTNodeType type = AST_ARRAY_LITERAL;

    NodeBuilder node = parser.build_node();
    node.consume(); // Consume '['

    while (true) {
        if (stream.get()->is(TKN_RBRACKET)) {
            node.consume();
            break;
        } else {
            ParseResult result = ExprParser(parser, true).parse();
            if (!result.is_valid) {
                return result;
            }

            if (stream.get()->is(TKN_COLON)) {
                type = AST_MAP_LITERAL;

                NodeBuilder pair_node = parser.build_node();
                pair_node.append_child(result.node);
                pair_node.consume(); // Consume ':'
                result = ExprParser(parser, true).parse();
                pair_node.append_child(result.node);

                node.append_child(pair_node.build(AST_MAP_LITERAL_ENTRY));
            } else if (stream.get()->is(TKN_SEMI)) {
                type = AST_STATIC_ARRAY_TYPE;
                node.consume(); // Consume ';'

                node.append_child(result.node);

                ParseResult result = ExprParser(*this).parse();
                if (result.is_valid) {
                    node.append_child(result.node);
                } else {
                    return node.build_error();
                }
            } else {
                node.append_child(result.node);
            }
        }

        if (stream.get()->is(TKN_RBRACKET)) {
            node.consume();
            break;
        } else if (stream.get()->is(TKN_COMMA)) {
            node.consume();
        } else {
            parser.report_generator.report_err_unexpected_token(parser.file, *stream.get());
            return {node.build(type), false};
        }
    }

    return node.build(type);
}

ParseResult ExprParser::parse_paren_expr() {
    NodeBuilder node = parser.build_node();
    node.consume(); // Consume '('

    ASTNode *sub_expression = ExprParser(parser, true).parse().node;

    if (stream.get()->is(TKN_COMMA)) {
        node.append_child(sub_expression);

        while (stream.get()->is(TKN_COMMA)) {
            node.consume(); // Consume ','

            if (stream.get()->is(TKN_RPAREN)) {
                break;
            }

            node.append_child(ExprParser(parser, true).parse().node);
        }

        node.consume(); // Consume ')'
        return node.build(AST_TUPLE_EXPR);
    }

    node.consume(); // Consume ')'
    node.append_child(sub_expression);

    return node.build(AST_PAREN_EXPR);
}

ParseResult ExprParser::parse_anon_struct_literal() {
    NodeBuilder node = parser.build_node();

    if (!allow_struct_literals) {
        parser.report_generator.report_err_unexpected_token(parser.file, *stream.get());
        return node.build_error();
    }

    ParseResult result = parse_struct_literal_body();
    node.append_child(result.node);

    if (!result.is_valid) {
        return node.build_error(AST_TYPELESS_STRUCT_LITERAL);
    }

    return node.build(AST_TYPELESS_STRUCT_LITERAL);
}

ParseResult ExprParser::parse_closure() {
    NodeBuilder node = parser.build_node();

    if (stream.get()->is(TKN_OR_OR)) {
        node.append_child(parser.consume_into_node(AST_PARAM_LIST));
    } else if (stream.get()->is(TKN_OR)) {
        ParseResult result = parser.parse_param_list(TKN_OR);
        if (!result.is_valid) {
            return node.build_error();
        }

        node.append_child(result.node);
    } else {
        ASSERT_UNREACHABLE;
    }

    if (stream.get()->is(TKN_ARROW)) {
        node.consume(); // Consume '->'
        node.append_child(parser.parse_return_type().node);
    } else {
        node.append_child(parser.create_node(AST_EMPTY));
    }

    if (!stream.get()->is(TKN_LBRACE) || type_expected) {
        return node.build(AST_CLOSURE_TYPE);
    }

    ParseResult result = parser.parse_stmt_block();
    if (!result.is_valid) {
        return node.build_error();
    }
    node.append_child(result.node);

    return node.build(AST_CLOSURE_LITERAL);
}

ParseResult ExprParser::parse_func_type() {
    NodeBuilder node = parser.build_node();
    node.consume(); // Consume 'func'

    if (!stream.get()->is(TKN_LPAREN)) {
        parser.report_generator.report_err_unexpected_token(parser.file, *stream.get());
        return node.build_error();
    }

    ParseResult result = parser.parse_param_list();
    node.append_child(result.node);

    if (!result.is_valid) {
        return node.build_error();
    }

    if (stream.get()->is(TKN_ARROW)) {
        node.consume(); // Consume '->'
        node.append_child(parser.parse_return_type().node);
    } else {
        node.append_child(parser.create_node(AST_EMPTY));
    }

    return node.build(AST_FUNC_TYPE);
}

ParseResult ExprParser::parse_self() {
    NodeBuilder node = parser.build_node();
    node.consume(); // Consume 'self'

    if (stream.get()->is(TKN_DOT) && stream.peek(1)->is(TKN_TYPE)) {
        node.consume(); // Consume '.'
        node.consume(); // Consume 'type'
        return node.build(AST_SELF_TYPE);
    }

    return node.build(AST_SELF);
}

ParseResult ExprParser::parse_if_expr() {
    NodeBuilder node = parser.build_node();

    NodeBuilder first_if = parser.build_node();
    first_if.consume(); // Consume 'if'

    ParseResult result = ExprParser(parser).parse();
    first_if.append_child(result.node);

    if (!result.is_valid) {
        first_if.append_child(parser.create_node(AST_ERROR));
        node.append_child(first_if.build_with_inferred_range(AST_IF_BRANCH));
        return {node.build_with_inferred_range(AST_IF_EXPR), false};
    }

    result = parser.parse_stmt_block();
    first_if.append_child(result.node);

    if (!result.is_valid) {
        node.append_child(first_if.build_with_inferred_range(AST_IF_BRANCH));
        return {node.build_with_inferred_range(AST_IF_EXPR), false};
    }

    node.append_child(first_if.build(AST_IF_BRANCH));

    while (stream.get()->is(TKN_ELSE)) {
        if (stream.peek(1)->is(TKN_IF)) {
            NodeBuilder else_if_node = parser.build_node();
            else_if_node.consume(); // Consume 'else'
            else_if_node.consume(); // Consume 'if'

            result = ExprParser(parser).parse();
            else_if_node.append_child(result.node);

            if (!result.is_valid) {
                else_if_node.append_child(parser.create_node(AST_ERROR));
                node.append_child(else_if_node.build_with_inferred_range(AST_ELSE_IF_BRANCH));
                return {node.build_with_inferred_range(AST_IF_BRANCH), false};
            }

            else_if_node.append_child(parser.parse_stmt_block().node);
            node.append_child(else_if_node.build(AST_ELSE_IF_BRANCH));
        } else if (stream.peek(1)->is(TKN_LBRACE)) {
            NodeBuilder else_node = parser.build_node();
            else_node.consume(); // Consume 'else'
            else_node.append_child(parser.parse_stmt_block().node);
            node.append_child(else_node.build(AST_ELSE_BRANCH));
        } else {
            stream.consume(); // Consume 'else'
            parser.report_generator.report_err_unexpected_token(parser.file, *stream.get());
            return node.build(AST_IF_EXPR);
        }
    }

    return node.build(AST_IF_EXPR);
}

ParseResult ExprParser::parse_return_expr() {
    NodeBuilder node = parser.build_node();
    node.consume(); // Consume 'return'

    if (!stream.get()->is(TKN_SEMI) && !stream.previous()->end_of_line) {
        ParseResult result = ExprParser(parser, true).parse();
        node.append_child(result.node);

        if (!result.is_valid) {
            return node.build_error(AST_RETURN_EXPR);
        }
    }

    return node.build(AST_RETURN_EXPR);
}

ParseResult ExprParser::parse_meta_expr() {
    NodeBuilder node = parser.build_node();
    node.consume(); // Consume 'meta'

    node.consume(); // Consume '('
    ParseResult result = parse();
    node.consume(); // Consume ')'

    node.append_child(result.node);
    return {node.build(AST_META_ACCESS), result.is_valid};
}

ParseResult ExprParser::parse_dot_expr(ASTNode *lhs_node) {
    NodeBuilder operator_node = parser.build_node();
    operator_node.set_start_position(lhs_node->range.start);

    operator_node.append_child(lhs_node);
    operator_node.consume(); // Consume '.'

    ParseResult result = parse_operand();
    operator_node.append_child(result.node);
    return {operator_node.build(AST_DOT_EXPR), result.is_valid};
}

ParseResult ExprParser::parse_call_expr(ASTNode *lhs_node) {
    ASTNode *node = parser.create_node(AST_CALL_EXPR);
    node->append_child(lhs_node);

    ParseResult result =
        parser.parse_list(AST_ARG_LIST, TKN_RPAREN, [this]() { return ExprParser(parser, true).parse(); });
    node->append_child(result.node);

    node->set_range_from_children();
    return {node, result.is_valid};
}

ParseResult ExprParser::parse_bracket_expr(ASTNode *lhs_node) {
    NodeBuilder node = parser.build_node();
    node.set_start_position(lhs_node->range.start);
    node.append_child(lhs_node);

    ParseResult result = parser.parse_list(AST_ARG_LIST, TKN_RBRACKET, [this]() { return ExprParser(parser).parse(); });
    node.append_child(result.node);

    return {node.build(AST_BRACKET_EXPR), result.is_valid};
}

ParseResult ExprParser::parse_struct_literal(ASTNode *lhs_node) {
    NodeBuilder node = parser.build_node();
    node.set_start_position(lhs_node->range.start);
    node.append_child(lhs_node);

    ParseResult result = parse_struct_literal_body();
    node.append_child(result.node);

    if (result.is_valid) {
        return node.build(AST_STRUCT_LITERAL);
    } else {
        return node.build_error(AST_STRUCT_LITERAL);
    }
}

ParseResult ExprParser::parse_struct_literal_body() {
    return parser.parse_list(AST_STRUCT_LITERAL_ENTRY_LIST, TKN_RBRACE, [this]() -> ParseResult {
        if (parser.is_at_completion_point()) {
            return {parser.parse_completion_point(), true};
        }

        NodeBuilder entry_node = parser.build_node();
        ASTNode *name_node;

        if (stream.get()->is(TKN_IDENTIFIER)) {
            name_node = parser.consume_into_node(AST_IDENTIFIER);
            entry_node.append_child(name_node);
        } else {
            parser.report_generator.report_err_expected_ident(parser.file, *stream.get());
            return entry_node.build_error();
        }

        if (stream.get()->is(TKN_COLON)) {
            entry_node.consume(); // Consume ':'
            entry_node.append_child(parse().node);
        }

        return entry_node.build(AST_STRUCT_LITERAL_ENTRY);
    });
}

ParseResult ExprParser::parse_level(
    ParseResult (ExprParser::*child_builder)(),
    ASTNodeType(token_checker)(TokenType type)
) {
    ParseResult result = (this->*child_builder)();
    if (!result.is_valid) {
        return result;
    }

    ASTNode *current_node = result.node;
    ASTNodeType type = token_checker(stream.get()->type);

    while (type != AST_INVALID) {
        Token *token = stream.consume();
        unsigned token_index = stream.get_position() - 1;

        ASTNode *operator_node = parser.create_node(type, token->range());
        operator_node->append_child(current_node);

        result = (this->*child_builder)();
        operator_node->append_child(result.node);
        operator_node->set_range_from_children();
        operator_node->tokens = parser.mod->create_token_index(token_index);
        current_node = operator_node;

        if (!result.is_valid) {
            return {current_node, false};
        }

        type = token_checker(stream.get()->type);
    }

    return current_node;
}

bool ExprParser::validate_integer_range(std::string_view stripped_value, unsigned base) {
    std::string_view max;

    switch (base) {
        case 2: max = "1111111111111111111111111111111111111111111111111111111111111111"; break;
        case 8: max = "1777777777777777777777"; break;
        case 10: max = "18446744073709551615"; break;
        case 16: max = "FFFFFFFFFFFFFFFF"; break;
        default: ASSERT_UNREACHABLE;
    }

    if (stripped_value.size() > max.size()) {
        return false;
    } else if (stripped_value.size() == max.size()) {
        for (unsigned i = 0; i < stripped_value.size(); i++) {
            unsigned digit_val = hex_digit_value(stripped_value[i]);
            unsigned digit_val_max = hex_digit_value(max[i]);

            if (digit_val > digit_val_max) {
                return false;
            } else if (digit_val < digit_val_max) {
                return true;
            }
        }
    }

    return true;
}

std::optional<unsigned> ExprParser::validate_escape_sequence(std::string_view value) {
    if (value.size() == 1) {
        return {};
    }

    if (utils::is_one_of(value[1], {'n', 'r', 't', '0', '\\', '\'', '\"'})) {
        return 2;
    } else if (value[1] == 'x') {
        if (value.size() >= 4 && is_hex_digit(value[2]) && is_hex_digit(value[3])) {
            return 4;
        } else {
            return {};
        }
    } else {
        return {};
    }
}

bool ExprParser::is_hex_digit(char c) {
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

unsigned ExprParser::hex_digit_value(char c) {
    if (c >= '0' && c <= '9') {
        return static_cast<unsigned>(c) - static_cast<unsigned>('0');
    } else if (c >= 'a' && c <= 'f') {
        return 10 + static_cast<unsigned>(c) - static_cast<unsigned>('a');
    } else if (c >= 'A' && c <= 'F') {
        return 10 + static_cast<unsigned>(c) - static_cast<unsigned>('A');
    } else {
        ASSERT_UNREACHABLE;
    }
}

} // namespace banjo
