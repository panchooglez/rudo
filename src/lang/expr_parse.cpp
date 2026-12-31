#include "lang/expr_parse.hpp"

#include "lang/refs.hpp"

namespace rudo {
namespace {

class ExprParser {
public:
    explicit ExprParser(TokenCursor& c) : c_(c) {}

    ExprPtr parse() { return or_(); }

private:
    TokenCursor& c_;
    int depth_ = 0;

    // Counts nesting levels and gives up early, so an expression
    // with thousands of parentheses cannot exhaust the stack.
    struct Level {
        explicit Level(ExprParser& p) : p_(p) {
            if (++p_.depth_ > kMaxExprDepth) {
                syntax_error(p_.c_.peek(), "expression nested too deeply (maximum " + std::to_string(kMaxExprDepth) + " levels)");
            }
        }
        ~Level() { --p_.depth_; }
        ExprParser& p_;
    };

    static std::shared_ptr<Expr> make(Expr::Kind kind, const Token& at, std::string text = {},
                                      std::vector<ExprPtr> args = {}) {
        auto e = std::make_shared<Expr>();
        e->kind = kind;
        e->text = std::move(text);
        e->args = std::move(args);
        e->line = at.line;
        e->col = at.col;
        return e;
    }

    [[noreturn]] void unexpected(const char* wanted) const {
        const Token& t = c_.peek();
        syntax_error(t, std::string("expected ") + wanted + ", found " + describe(t));
    }

    void close_paren(const Token& open) {
        if (!c_.symbol(")")) {
            const Token& bad = c_.peek();
            syntax_error(bad, "expected ')' to close the '(' at " + std::to_string(open.line) + ":" +
                                  std::to_string(open.col) + ", found " + describe(bad));
        }
        c_.next();
    }

    ExprPtr or_() {
        ExprPtr left = and_();
        while (c_.word("or")) {
            const Token& op = c_.next();
            left = make(Expr::Kind::Binary, op, "or", {left, and_()});
        }
        return left;
    }

    ExprPtr and_() {
        ExprPtr left = not_();
        while (c_.word("and")) {
            const Token& op = c_.next();
            left = make(Expr::Kind::Binary, op, "and", {left, not_()});
        }
        return left;
    }

    ExprPtr not_() {
        if (c_.word("not")) {
            Level level(*this);
            const Token& op = c_.next();
            return make(Expr::Kind::Unary, op, "not", {not_()});
        }
        return cmp();
    }

    bool at_comparison() const {
        for (const char* op : {"<", "<=", ">", ">=", "==", "!="}) {
            if (c_.symbol(op)) return true;
        }
        return false;
    }

    ExprPtr cmp() {
        ExprPtr left = sum();
        if (!at_comparison()) return left;
        const Token& op = c_.next();
        ExprPtr node = make(Expr::Kind::Binary, op, op.text, {left, sum()});
        if (at_comparison()) {
            syntax_error(c_.peek(), "comparisons cannot be chained; use `and` (for example: a < b and b < c)");
        }
        return node;
    }

    ExprPtr sum() {
        ExprPtr left = mul();
        while (c_.symbol("+") || c_.symbol("-")) {
            const Token& op = c_.next();
            left = make(Expr::Kind::Binary, op, op.text, {left, mul()});
        }
        return left;
    }

    ExprPtr mul() {
        ExprPtr left = unary();
        while (c_.symbol("*") || c_.symbol("/")) {
            const Token& op = c_.next();
            left = make(Expr::Kind::Binary, op, op.text, {left, unary()});
        }
        return left;
    }

    ExprPtr unary() {
        if (c_.symbol("-")) {
            Level level(*this);
            const Token& op = c_.next();
            return make(Expr::Kind::Unary, op, "-", {unary()});
        }
        return primary();
    }

    ExprPtr primary() {
        const Token& t = c_.peek();
        switch (t.kind) {
            case Tok::Number: {
                c_.next();
                auto e = make(Expr::Kind::Number, t, t.text);
                e->number = t.number;
                return e;
            }
            case Tok::String:
                c_.next();
                return make(Expr::Kind::String, t, t.text);
            case Tok::Symbol:
                if (t.text == "(") {
                    Level level(*this);
                    c_.next();
                    ExprPtr inner = or_();
                    close_paren(t);
                    return inner;
                }
                unexpected("a value");
            case Tok::Ident:
                return identifier(t);
            default:
                unexpected("a value");
        }
    }

    ExprPtr identifier(const Token& t) {
        const std::string& name = t.text;
        if (name == "true" || name == "false") {
            c_.next();
            auto e = make(Expr::Kind::Bool, t, name);
            e->boolean = name == "true";
            return e;
        }
        if (name == "abs" || name == "len") {
            c_.next();
            if (!c_.symbol("(")) {
                syntax_error(c_.peek(), "`" + name + "` is a function: expected '(', found " + describe(c_.peek()));
            }
            Level level(*this);
            const Token& open = c_.next();
            ExprPtr arg = or_();
            close_paren(open);
            return make(Expr::Kind::Call, t, name, {arg});
        }
        if (name == "and" || name == "or" || name == "not") unexpected("a value");
        if (c_.symbol("(", 1)) syntax_error(t, "`" + name + "` is not a function (only abs and len exist)");
        if (c_.symbol("=", 1)) {
            syntax_error(t, "expected a value, found `" + name +
                                "`, which looks like the name of the next field: is the expression missing on the previous line?");
        }
        return make(Expr::Kind::Ident, t, take_reference(c_));
    }
};

}  // namespace

ExprPtr read_expr(TokenCursor& cursor) { return ExprParser(cursor).parse(); }

Result<ExprPtr> parse_expr(TokenCursor& cursor) {
    try {
        return read_expr(cursor);
    } catch (const SyntaxError& e) {
        return std::unexpected(e.error);
    }
}

Result<ExprPtr> parse_expr_text(std::string_view text) {
    auto tokens = lex(text);
    if (!tokens) return std::unexpected(tokens.error());
    TokenCursor cursor(*tokens);
    auto e = parse_expr(cursor);
    if (e && cursor.peek().kind != Tok::End) {
        const Token& t = cursor.peek();
        return fail_at(t.line, t.col, "unexpected " + describe(t) + " after the expression");
    }
    return e;
}

std::string show(const Expr& e) {
    switch (e.kind) {
        case Expr::Kind::Number:
        case Expr::Kind::Ident:
        case Expr::Kind::Bool: return e.text;
        case Expr::Kind::String: return "\"" + e.text + "\"";
        default: break;
    }
    std::string s = "(" + e.text;
    for (const ExprPtr& a : e.args) s += " " + show(*a);
    return s + ")";
}

}  // namespace rudo
