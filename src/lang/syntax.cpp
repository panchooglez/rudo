#include "lang/syntax.hpp"

#include "core/text.hpp"

namespace rudo {

void SyntaxReader::expected(const std::string& expectation) const { syntax_error(peek(), expectation + ", found " + describe(peek())); }

void SyntaxReader::take_symbol(std::string_view symbol, const std::string& expectation) {
    if (!accept(symbol)) expected(expectation);
}

const Token& SyntaxReader::take_identifier(const std::string& expectation) {
    if (peek().kind != Tok::Ident) expected(expectation);
    return cursor.next();
}

const Token& SyntaxReader::take_quoted(const std::string& expectation) {
    if (peek().kind != Tok::String) expected(expectation);
    return cursor.next();
}

const Token& SyntaxReader::take_text(const std::string& expectation) {
    if (peek().kind != Tok::String && peek().kind != Tok::Text) expected(expectation);
    return cursor.next();
}

const Token& SyntaxReader::take_name(const std::string& field, const std::string& expectation) {
    const Token& name = take_quoted(expectation);
    if (is_blank(name.text)) error(name, "`" + field + "` cannot be empty");
    return name;
}

bool SyntaxReader::accept(std::string_view symbol) {
    if (!cursor.symbol(symbol)) return false;
    cursor.next();
    return true;
}

bool SyntaxReader::accept_word(std::string_view word) {
    if (!cursor.word(word)) return false;
    cursor.next();
    return true;
}

bool SyntaxReader::another_item(std::string_view closing) {
    if (accept(",")) return true;
    if (accept(closing)) return false;
    expected("expected ',' or '" + std::string(closing) + "'");
}

std::optional<int> SyntaxReader::take_integer(const std::string& field) {
    const Token& first = peek();
    const bool negative = cursor.symbol("-") && cursor.peek(1).kind == Tok::Number;
    if (negative) cursor.next();
    if (peek().kind != Tok::Number) expected("`" + field + "` expects an integer");
    const Token& n = cursor.next();
    constexpr double kTooLarge = 1e9;
    if (!n.integer) error(first, "`" + field + "` expects an integer (found " + n.text + ")");
    else if (negative) error(first, "`" + field + "` cannot be negative");
    else if (n.number > kTooLarge) error(first, "`" + field + "` is too large (" + n.text + ")");
    else return static_cast<int>(n.number);
    return std::nullopt;
}

std::optional<int> SyntaxReader::take_integer_between(const std::string& field, int low, int high, const std::string& what) {
    const Token& at = peek();
    const std::optional<int> n = take_integer(field);
    if (!n || (*n >= low && *n <= high)) return n;
    error(at, what + " must be between " + std::to_string(low) + " and " + std::to_string(high));
    return std::nullopt;
}

}  // namespace rudo
