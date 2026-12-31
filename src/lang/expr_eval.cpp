#include "lang/expr_eval.hpp"

#include "lang/refs.hpp"

namespace rudo {

namespace {

struct EvalFailure {
    std::string msg;
};

}  // namespace

std::string show_number(double d) {
    char buf[32];
    const auto r = std::to_chars(buf, buf + sizeof buf, d);
    return std::string(buf, r.ptr);
}

std::string show_value(const Value& v) {
    if (const auto* d = std::get_if<double>(&v)) return show_number(*d);
    if (const auto* s = std::get_if<std::string>(&v)) return quote(*s);
    return std::get<bool>(v) ? "true" : "false";
}

namespace {

// Number of characters (not bytes): "Café" has 4.
double utf8_length(const std::string& s) {
    double n = 0;
    for (const char c : s) n += (static_cast<unsigned char>(c) & 0xC0) != 0x80;
    return n;
}

class Evaluator {
public:
    explicit Evaluator(const Json& response) : response_(response) {}

    Value eval(const Expr& e) {
        using K = Expr::Kind;
        switch (e.kind) {
            case K::Number: return e.number;
            case K::String: return e.text;
            case K::Bool: return e.boolean;
            case K::Ident: return variable(e.text);
            case K::Unary:
                if (e.text == "not") return !boolean(eval(*e.args[0]));
                return finite(-number(eval(*e.args[0])));
            case K::Call: {
                if (e.text == "len") {
                    // len(list): type checking only lets a list through as the direct argument of len.
                    if (const std::optional<double> n = list_length(*e.args[0])) return *n;
                }
                const Value arg = eval(*e.args[0]);
                if (e.text == "len") return utf8_length(text(arg));
                return std::fabs(number(arg));
            }
            case K::Binary: return binary(e);
        }
        throw EvalFailure{"unknown expression"};
    }

private:
    const Json& response_;

    Value binary(const Expr& e) {
        const std::string& op = e.text;
        // and/or evaluate the right side only if needed: `b != 0 and a / b > 1` is safe.
        if (op == "and") return boolean(eval(*e.args[0])) && boolean(eval(*e.args[1]));
        if (op == "or") return boolean(eval(*e.args[0])) || boolean(eval(*e.args[1]));

        const Value l = eval(*e.args[0]);
        const Value r = eval(*e.args[1]);
        if (op == "==") return l == r;
        if (op == "!=") return !(l == r);

        const double a = number(l), b = number(r);
        if (op == "+") return finite(a + b);
        if (op == "-") return finite(a - b);
        if (op == "*") return finite(a * b);
        if (op == "/") {
            if (b == 0) throw EvalFailure{"division by zero"};
            return finite(a / b);
        }
        if (op == "<") return a < b;
        if (op == "<=") return a <= b;
        if (op == ">") return a > b;
        return a >= b;  // ">="
    }

    static double finite(double d) {
        if (!std::isfinite(d)) throw EvalFailure{"the result is not a finite number (overflow)"};
        return d;
    }
    static double number(const Value& v) {
        if (const auto* d = std::get_if<double>(&v)) return *d;
        throw EvalFailure{"expected a number (were types checked at load time?)"};
    }
    static bool boolean(const Value& v) {
        if (const auto* b = std::get_if<bool>(&v)) return *b;
        throw EvalFailure{"expected true/false (were types checked at load time?)"};
    }
    static const std::string& text(const Value& v) {
        if (const auto* s = std::get_if<std::string>(&v)) return *s;
        throw EvalFailure{"expected a text (were types checked at load time?)"};
    }

    // How many items the list `e` refers to has; empty if `e` is not a list.
    std::optional<double> list_length(const Expr& e) const {
        if (e.kind != Expr::Kind::Ident) return std::nullopt;
        const Json::Array* items = as_array(find_ref(response_, e.text));
        if (!items) return std::nullopt;
        return static_cast<double>(items->size());
    }

    Value variable(const std::string& name) const {
        const Json* j = find_ref(response_, name);
        if (!j) throw EvalFailure{"missing field `" + name + "` in the response"};
        if (const auto* d = as_number(j)) return finite(*d);
        if (const auto* s = as_string(j)) return *s;
        if (const auto* b = as_bool(j)) return *b;
        throw EvalFailure{"field `" + name + "` is not a number, a text or a bool"};
    }
};

}  // namespace

void collect_names(const Expr& e, std::vector<std::string>& out) {
    if (e.kind == Expr::Kind::Ident && std::find(out.begin(), out.end(), e.text) == out.end()) out.push_back(e.text);
    for (const ExprPtr& a : e.args) collect_names(*a, out);
}

Result<Value> evaluate(const Expr& e, const Json& response) {
    try {
        return Evaluator(response).eval(e);
    } catch (const EvalFailure& f) {
        return fail(f.msg);
    }
}

CheckOutcome run_check(const Expr& check, const Json& response) {
    CheckOutcome out;

    std::string with;  // " with base=100, vat=21"
    std::vector<std::string> names;
    collect_names(check, names);
    for (const std::string& n : names) {
        with += with.empty() ? " with " : ", ";
        with += n + "=";
        const Json* value = find_ref(response, n);
        if (const auto* d = as_number(value)) with += show_number(*d);
        else if (const auto* s = as_string(value)) with += quote(*s);
        else if (const auto* b = as_bool(value)) with += *b ? "true" : "false";
        else with += "(missing)";
    }
    const std::string rule = "The check `" + format_expr(check) + "` ";

    const Result<Value> v = evaluate(check, response);
    if (!v) {
        out.status = CheckStatus::Errored;
        out.reason = rule + "could not be evaluated (" + v.error().msg + ")" + with;
    } else if (const auto* b = std::get_if<bool>(&*v); !b) {
        out.status = CheckStatus::Errored;
        out.reason = rule + "does not give true or false" + with;
    } else if (!*b) {
        out.status = CheckStatus::Failed;
        out.reason = rule + "failed" + with;
    }
    return out;
}

}  // namespace rudo
