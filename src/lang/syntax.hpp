// syntax.hpp · what every part of the parser shares: the cursor, the diagnostics and the "expected X, found Y".
//
// A syntax error is thrown (SyntaxError) because going on would mean guessing. Any other problem is
// added to `diagnostics` and the reading continues, to report them all at once.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "lang/lexer.hpp"
#include "lang/program.hpp"

namespace rudo {

class SyntaxReader {
public:
    explicit SyntaxReader(const std::vector<Token>& tokens) : cursor(tokens) {}

    TokenCursor cursor;
    std::vector<Diagnostic> diagnostics;

    const Token& peek() const { return cursor.peek(); }
    bool at_end() const { return peek().kind == Tok::End; }

    // Stops at the current token: "<expectation>, found <token>".
    [[noreturn]] void expected(const std::string& expectation) const;

    // Each `take` consumes one token or stops with `expectation`.
    void take_symbol(std::string_view symbol, const std::string& expectation);
    const Token& take_identifier(const std::string& expectation);
    const Token& take_quoted(const std::string& expectation);          // "…"
    const Token& take_text(const std::string& expectation);            // "…" or """…"""
    const Token& take_name(const std::string& field, const std::string& expectation);  // "…", and reports it if blank

    // Consumes the symbol or the word if it is there.
    bool accept(std::string_view symbol);
    bool accept_word(std::string_view word);

    // After an item of a list: consumes a `,` (true: another item may come) or the closing symbol (false).
    bool another_item(std::string_view closing);

    // An unsigned integer. If the value is wrong but reading can go on, reports it and returns nothing.
    std::optional<int> take_integer(const std::string& field);
    // The same, between two limits. `what` begins the message: "<what> must be between 1 and 64".
    std::optional<int> take_integer_between(const std::string& field, int low, int high, const std::string& what);

    void error(int line, int col, std::string msg) { diagnostics.push_back({std::move(msg), line, col, false}); }
    void error(const Token& at, std::string msg) { error(at.line, at.col, std::move(msg)); }
    void warning(int line, int col, std::string msg) { diagnostics.push_back({std::move(msg), line, col, true}); }
};

}  // namespace rudo
