#ifndef BANJO_PARSER_EXPR_PARSER_H
#define BANJO_PARSER_EXPR_PARSER_H

#include "banjo/ast/ast_node.hpp"
#include "banjo/lexer/token.hpp"
#include "banjo/parser/node_builder.hpp"
#include "banjo/parser/parser.hpp"
#include <optional>

namespace banjo {

class ExprParser {

private:
    Parser &parser;
    TokenStream &stream;
    bool allow_struct_literals;

    bool type_expected = false;

public:
    ExprParser(Parser &parser, bool allow_struct_literals = false);
    ParseResult parse();
    ParseResult parse_type();

    ParseResult parse_range_level();
    ParseResult parse_or_level();
    ParseResult parse_and_level();
    ParseResult parse_cmp_level();
    ParseResult parse_bit_or_level();
    ParseResult parse_bit_xor_level();
    ParseResult parse_bit_and_level();
    ParseResult parse_bit_shift_level();
    ParseResult parse_add_level();
    ParseResult parse_mul_level();
    ParseResult parse_cast_level();
    ParseResult parse_result_level();
    ParseResult parse_try_level();
    ParseResult parse_unary_level();
    ParseResult parse_post_operand();
    ParseResult parse_operand();

    ParseResult parse_number_literal();
    ParseResult parse_int_literal();
    ParseResult parse_fp_literal();
    ParseResult parse_char_literal();
    ParseResult parse_string_literal();
    ParseResult parse_array_literal();
    ParseResult parse_paren_expr();
    ParseResult parse_anon_struct_literal();
    ParseResult parse_closure();
    ParseResult parse_func_type();
    ParseResult parse_self();
    ParseResult parse_if_expr();
    ParseResult parse_return_expr();
    ParseResult parse_meta_expr();

    ParseResult parse_dot_expr(ASTNode *lhs_node);
    ParseResult parse_call_expr(ASTNode *lhs_node);
    ParseResult parse_bracket_expr(ASTNode *lhs_node);
    ParseResult parse_struct_literal(ASTNode *lhs_node);

    ParseResult parse_struct_literal_body();
    ParseResult parse_level(ParseResult (ExprParser::*child_builder)(), ASTNodeType(token_checker)(TokenType type));

    bool validate_integer_range(std::string_view stripped_value, unsigned base);
    std::optional<unsigned> validate_escape_sequence(std::string_view value);

    bool is_hex_digit(char c);
    unsigned hex_digit_value(char c);
};

} // namespace banjo

#endif
