#include "lang/lexer.hpp"

namespace rudo {

[[noreturn]] void syntax_error(int line, int col, std::string msg) {
    throw SyntaxError{{.msg = std::move(msg), .line = line, .col = col}};
}

[[noreturn]] void syntax_error(const Token& at, std::string msg) {
    syntax_error(at.line, at.col, std::move(msg));
}

std::string describe(const Token& t) {
    switch (t.kind) {
        case Tok::End: return "the end of the file";
        case Tok::Ident: return "`" + t.text + "`";
        case Tok::Number: return "the number " + t.text;
        case Tok::String: return "a quoted text";
        case Tok::Text: return "a multi-line text";
        case Tok::Symbol: return "'" + t.text + "'";
    }
    return "?";
}

namespace {

class Lexer {
public:
    explicit Lexer(std::string_view s) : s_(s) {
        if (s_.starts_with("\xEF\xBB\xBF")) i_ = 3;  // UTF-8 BOM (added by Windows Notepad)
    }

    std::vector<Token> run() {
        std::vector<Token> out;
        for (;;) {
            skip_trivia();
            Token t;
            t.line = line_;
            t.col = col_;
            if (at_end()) {
                t.kind = Tok::End;
                out.push_back(std::move(t));
                return out;
            }
            const char c = peek();
            if (is_alpha(c)) {
                ident(t);
            } else if (is_digit(c)) {
                number(t);
            } else if (c == '"') {
                if (peek(1) == '"' && peek(2) == '"') text(t);
                else string(t);
            } else {
                symbol(t);
            }
            out.push_back(std::move(t));
        }
    }

private:
    std::string_view s_;
    std::size_t i_ = 0;
    int line_ = 1, col_ = 1;

    bool at_end() const { return i_ >= s_.size(); }
    char peek(std::size_t k = 0) const { return i_ + k < s_.size() ? s_[i_ + k] : '\0'; }
    static bool is_digit(char c) { return c >= '0' && c <= '9'; }
    static bool is_alpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }

    void advance() {
        if (s_[i_] == '\n') {
            ++line_;
            col_ = 1;
        } else {
            ++col_;
        }
        ++i_;
    }

    void skip_trivia() {
        while (!at_end()) {
            const char c = peek();
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                advance();
            } else if (c == '#') {
                while (!at_end() && peek() != '\n') advance();
            } else {
                break;
            }
        }
    }

    void ident(Token& t) {
        const std::size_t start = i_;
        // A name can have dots between its parts: `extract.total` (field `total` of step
        // `extract`) is ONE identifier. A dot that is not followed by a letter is not part of it.
        for (;;) {
            while (is_alpha(peek()) || is_digit(peek())) advance();
            if (peek() == '.' && is_alpha(peek(1))) {
                advance();
                continue;
            }
            break;
        }
        t.kind = Tok::Ident;
        t.text = std::string(s_.substr(start, i_ - start));
    }

    void number(Token& t) {
        const std::size_t start = i_;
        while (is_digit(peek())) advance();
        t.integer = true;
        if (peek() == '.') {
            if (!is_digit(peek(1))) syntax_error(line_, col_, "expected a digit after the decimal point");
            advance();
            while (is_digit(peek())) advance();
            t.integer = false;
        }
        t.kind = Tok::Number;
        t.text = std::string(s_.substr(start, i_ - start));
        std::from_chars(t.text.data(), t.text.data() + t.text.size(), t.number);
    }

    void string(Token& t) {
        const auto unterminated = [&] {
            syntax_error(t.line, t.col, "unterminated string: the closing quote is missing on the same line");
        };
        advance();  // "
        std::string out;
        for (;;) {
            if (at_end() || peek() == '\n') unterminated();
            const char c = peek();
            if (c == '"') {
                advance();
                break;
            }
            if (c == '\\') {
                const int esc_line = line_, esc_col = col_;
                advance();
                if (at_end() || peek() == '\n') unterminated();
                switch (peek()) {
                    case '"': out += '"'; break;
                    case '\\': out += '\\'; break;
                    case 'n': out += '\n'; break;
                    case 't': out += '\t'; break;
                    default:
                        syntax_error(esc_line, esc_col,
                                     std::string("invalid escape `\\") + peek() + "` (valid: \\\" \\\\ \\n \\t)");
                }
                advance();
                continue;
            }
            out += c;
            advance();
        }
        t.kind = Tok::String;
        t.text = std::move(out);
    }

    void text(Token& t) {
        advance(), advance(), advance();  // """
        // As in TOML: a line break right after the opening does not count.
        if (peek() == '\r' && peek(1) == '\n') advance(), advance();
        else if (peek() == '\n') advance();
        t.text_line = line_;
        t.text_col = col_;
        std::string out;
        for (;;) {
            if (at_end()) syntax_error(t.line, t.col, "unterminated multi-line text: the closing \"\"\" is missing");
            if (peek() == '"' && peek(1) == '"' && peek(2) == '"') {
                advance(), advance(), advance();
                break;
            }
            if (peek() != '\r') out += peek();  // Windows files carry \r\n
            advance();
        }
        t.kind = Tok::Text;
        t.text = std::move(out);
    }

    void symbol(Token& t) {
        const char c = peek(), n = peek(1);
        t.kind = Tok::Symbol;
        if ((c == '<' || c == '>' || c == '=' || c == '!') && n == '=') {
            t.text = std::string{c, n};
            advance(), advance();
            return;
        }
        if (c == '-' && n == '>') {
            t.text = "->";
            advance(), advance();
            return;
        }
        if ((c == '&' && n == '&') || (c == '|' && n == '|')) {
            syntax_error(t, std::string("`") + c + n + "` does not exist; use `" + (c == '&' ? "and" : "or") + "`");
        }
        static constexpr std::string_view singles = "{}[](),:=<>+-*/|";
        if (c != '\0' && singles.find(c) != std::string_view::npos) {
            t.text = std::string(1, c);
            advance();
            return;
        }
        if (c == '!') syntax_error(t, "`!` is only valid in `!=`; use `not` to negate");
        const auto u = static_cast<unsigned char>(c);
        if (u >= 0x20 && u < 0x7f) syntax_error(t, std::string("unexpected character '") + c + "'");
        static constexpr char hex[] = "0123456789abcdef";
        syntax_error(t, std::string("unexpected character (byte 0x") + hex[u >> 4] + hex[u & 15] + ")");
    }
};

}  // namespace

Result<std::vector<Token>> lex(std::string_view text) {
    try {
        return Lexer(text).run();
    } catch (const SyntaxError& e) {
        return std::unexpected(e.error);
    }
}

}  // namespace rudo
