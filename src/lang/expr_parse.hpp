// expr_parse.hpp · from text to tree: the expressions of `check`, `when` and `match`.
//
//   expr    = and { "or" and } ;
//   and     = not { "and" not } ;
//   not     = "not" not | cmp ;
//   cmp     = sum [ ( "<" | "<=" | ">" | ">=" | "==" | "!=" ) sum ] ;
//   sum     = mul { ( "+" | "-" ) mul } ;
//   mul     = unary { ( "*" | "/" ) unary } ;
//   unary   = "-" unary | primary ;
//   primary = NUMBER | STRING | "true" | "false" | IDENT
//           | ( "abs" | "len" ) "(" expr ")" | "(" expr ")" ;
//
// Comparisons do not chain: `a < b < c` is an error.
#pragma once

#include <algorithm>
#include <charconv>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "core/json.hpp"
#include "lang/lexer.hpp"

namespace rudo {

struct Expr;
using ExprPtr = std::shared_ptr<const Expr>;

struct Expr {
    enum class Kind { Number, String, Bool, Ident, Unary, Binary, Call };

    Kind kind = Kind::Number;
    // Ident: the name · String: the value · Unary/Binary: the operator ("-", "not",
    // "+", "and", "<=", …) · Call: the function ("abs", "len").
    std::string text;
    double number = 0;           // Number
    bool boolean = false;        // Bool
    std::vector<ExprPtr> args;   // Unary: 1 · Binary: 2 · Call: 1
    int line = 0, col = 0;       // position in the file
};

inline constexpr int kMaxExprDepth = 64;

// Reads an expression from the current position. Throws SyntaxError: it is for the parser of the file.
ExprPtr read_expr(TokenCursor& cursor);

// Reads an expression from the current cursor position.
Result<ExprPtr> parse_expr(TokenCursor& cursor);

// Reads a text that is just an expression (useful in tests).
Result<ExprPtr> parse_expr_text(std::string_view text);

// The expression with prefix parentheses, for debugging and testing: (< (abs (- (+ base vat) total)) 0.01)
std::string show(const Expr& e);

}  // namespace rudo
