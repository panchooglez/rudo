#include "lang/expr_types.hpp"

namespace rudo {

std::string quote(const std::string& s) {
    std::string out = "\"";
    for (const char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\t': out += "\\t"; break;
            default: out += c;
        }
    }
    return out + "\"";
}

namespace {

// Higher number = binds tighter.
int precedence(const Expr& e) {
    switch (e.kind) {
        case Expr::Kind::Binary:
            if (e.text == "or") return 1;
            if (e.text == "and") return 2;
            if (e.text == "+" || e.text == "-") return 5;
            if (e.text == "*" || e.text == "/") return 6;
            return 4;  // comparisons
        case Expr::Kind::Unary: return e.text == "not" ? 3 : 7;
        default: return 8;
    }
}

}  // namespace

std::string format_expr(const Expr& e) {
    using K = Expr::Kind;
    const auto child = [](const Expr& c, int min_precedence) {
        const std::string s = format_expr(c);
        return precedence(c) < min_precedence ? "(" + s + ")" : s;
    };
    switch (e.kind) {
        case K::Number:
        case K::Ident:
        case K::Bool: return e.text;
        case K::String: return quote(e.text);
        case K::Call: return e.text + "(" + format_expr(*e.args[0]) + ")";
        case K::Unary: {
            const int p = precedence(e);
            return (e.text == "not" ? "not " : "-") + child(*e.args[0], p);
        }
        case K::Binary: {
            const int p = precedence(e);
            // All of them associate to the left; comparisons do not chain, so
            // both of their sides must bind tighter.
            const bool comparison = p == 4;
            return child(*e.args[0], comparison ? p + 1 : p) + " " + e.text + " " + child(*e.args[1], p + 1);
        }
    }
    return "?";
}

const char* noun(ExprType t) {
    switch (t) {
        case ExprType::Number: return "a number";
        case ExprType::String: return "a text";
        case ExprType::Bool: return "a true/false value";
        case ExprType::List: return "a list";
    }
    return "?";
}

namespace {

class TypeChecker {
public:
    explicit TypeChecker(const std::vector<Variable>& vars) : vars_(vars) {}

    TypeCheck run(const Expr& root) {
        TypeCheck r;
        r.type = visit(root);
        r.errors = std::move(errors_);
        return r;
    }

private:
    using T = std::optional<ExprType>;  // empty = unknown (already reported): no follow-up errors
    const std::vector<Variable>& vars_;
    std::vector<Error> errors_;

    void error(const Expr& at, std::string msg) {
        Error e;
        e.msg = std::move(msg);
        e.line = at.line;
        e.col = at.col;
        errors_.push_back(std::move(e));
    }

    static const char* plural(ExprType t) {
        switch (t) {
            case ExprType::Number: return "numbers";
            case ExprType::String: return "texts";
            case ExprType::Bool: return "true/false values";
            case ExprType::List: return "lists";
        }
        return "?";
    }

    // Operation whose two sides must be of one type.
    void both(const Expr& e, ExprType wanted, T l, T r) {
        const bool bad_l = l && *l != wanted, bad_r = r && *r != wanted;
        if (!bad_l && !bad_r) return;
        std::string what;
        if (bad_l) what = std::string("the left side is ") + noun(*l);
        if (bad_l && bad_r) what += " and the right side is ";
        else if (bad_r) what += "the right side is ";
        if (bad_r) what += noun(*r);
        error(e, "`" + e.text + "` needs " + plural(wanted) + ", but " + what);
    }

    // Operation with a single operand.
    void one(const Expr& e, ExprType wanted, T t) {
        if (t && *t != wanted) {
            error(e, "`" + e.text + "` needs " + noun(wanted) + ", but this is " + noun(*t));
        }
    }

    T visit(const Expr& e) {
        using K = Expr::Kind;
        switch (e.kind) {
            case K::Number: return ExprType::Number;
            case K::String: return ExprType::String;
            case K::Bool: return ExprType::Bool;
            case K::Ident: return lookup(e);
            case K::Unary: {
                const T t = visit(*e.args[0]);
                if (e.text == "not") {
                    one(e, ExprType::Bool, t);
                    return ExprType::Bool;
                }
                one(e, ExprType::Number, t);
                return ExprType::Number;
            }
            case K::Call: {
                const T t = visit(*e.args[0]);
                if (e.text == "len" && t && *t == ExprType::List) return ExprType::Number;  // len(list) = how many items
                one(e, e.text == "len" ? ExprType::String : ExprType::Number, t);
                return ExprType::Number;
            }
            case K::Binary: {
                const T l = visit(*e.args[0]);
                const T r = visit(*e.args[1]);
                const std::string& op = e.text;
                if (op == "and" || op == "or") {
                    both(e, ExprType::Bool, l, r);
                    return ExprType::Bool;
                }
                if (op == "==" || op == "!=") {
                    if (l && r && *l != *r) {
                        error(e, "`" + op + "` compares values of the same type, but this compares " + noun(*l) +
                                     " with " + noun(*r));
                    } else if (l && *l == ExprType::List) {
                        error(e, "`" + op + "` cannot compare lists: compare how many items they have, with `len`");
                    }
                    return ExprType::Bool;
                }
                both(e, ExprType::Number, l, r);  // + - * /  and  < <= > >=
                const bool arithmetic = op == "+" || op == "-" || op == "*" || op == "/";
                return arithmetic ? ExprType::Number : ExprType::Bool;
            }
        }
        return std::nullopt;
    }

    T lookup(const Expr& e) {
        std::string names;
        for (const Variable& v : vars_) {
            if (v.name == e.text) return v.type;
            if (!names.empty()) names += ", ";
            names += v.name;
        }
        error(e, "`" + e.text + "` does not exist in output (available: " + names + ")");
        return std::nullopt;
    }
};

}  // namespace

TypeCheck check_types(const Expr& root, const std::vector<Variable>& vars) {
    return TypeChecker(vars).run(root);
}

}  // namespace rudo
