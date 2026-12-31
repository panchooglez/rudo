// lexer.hpp · splits a .flow file into words and symbols.
//
// It ignores line breaks: the language does not depend on them. Comments
// start with # (outside strings) and run to the end of the line.
// Lines and columns start at 1; the column counts bytes.
#pragma once

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "core/json.hpp"  // Error, Result

namespace rudo {

enum class Tok {
    Ident,   // flow, step, model, total, abs…  (keywords are Ident: the parser decides)
    Number,  // 12, 0.01
    String,  // "quoted, on a single line"
    Text,    // """text spanning
             //    several lines"""
    Symbol,  // { } ( ) [ ] , : = < <= > >= == != + - * / | ->
    End,     // always the last token
};

struct Token {
    Tok kind = Tok::End;
    // Ident: the name · Number: the literal as written · String/Text: the contents
    // (without quotes, escapes already resolved) · Symbol: the symbol.
    std::string text;
    double number = 0;                 // Number
    bool integer = false;              // Number without a decimal part
    int line = 1, col = 1;             // where the token starts
    int text_line = 0, text_col = 0;   // Text: where the contents start
};

// Thrown inside the lexer and the parser to unwind the recursion. The
// public functions catch it and return a Result or a Diagnostic.
struct SyntaxError {
    Error error;
};

[[noreturn]] void syntax_error(int line, int col, std::string msg);
[[noreturn]] void syntax_error(const Token& at, std::string msg);

// How to name a token in an error message: `total`, '(', the number 2.5…
std::string describe(const Token& t);

// Splits the text into tokens. The last one is always Tok::End.
Result<std::vector<Token>> lex(std::string_view text);

// Walks over the tokens. Once it reaches the end it stays at Tok::End.
class TokenCursor {
public:
    explicit TokenCursor(const std::vector<Token>& tokens) : t_(tokens) {}

    const Token& peek(std::size_t k = 0) const { return t_[std::min(i_ + k, t_.size() - 1)]; }
    const Token& next() {
        const Token& r = peek();
        if (i_ + 1 < t_.size()) ++i_;
        return r;
    }
    bool symbol(std::string_view s, std::size_t k = 0) const {
        const Token& t = peek(k);
        return t.kind == Tok::Symbol && t.text == s;
    }
    bool word(std::string_view s, std::size_t k = 0) const {
        const Token& t = peek(k);
        return t.kind == Tok::Ident && t.text == s;
    }

private:
    const std::vector<Token>& t_;
    std::size_t i_ = 0;
};

}  // namespace rudo
