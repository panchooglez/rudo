// Tests: evaluating `check`, checking types at load time and failing without breaking.
#include <fstream>
#include <iterator>
#include <string>

#include "support.hpp"
#include "minitest.hpp"

using namespace rudo;

namespace {

ExprPtr must_parse(std::string_view text) {
    auto e = parse_expr_text(text);
    if (!e) {
        std::printf("    `%.*s` could not be read: %s\n", static_cast<int>(text.size()), text.data(), e.error().msg.c_str());
        ++minitest::failures_in_current();
        return parse_expr_text("false").value();
    }
    return *e;
}

Json must_json(std::string_view text) {
    auto j = parse(text);
    if (!j) {
        std::printf("    invalid test JSON: %s\n", j.error().msg.c_str());
        ++minitest::failures_in_current();
        return Json{};
    }
    return *j;
}

// Value of an expression as text ("14", "\"abc\"", "true") or "ERROR: reason".
std::string ev(std::string_view expr, std::string_view json = "{}") {
    const ExprPtr e = must_parse(expr);
    auto v = evaluate(*e, must_json(json));
    if (!v) return "ERROR: " + v.error().msg;
    return show_value(*v);
}

CheckOutcome check(std::string_view expr, std::string_view json) {
    return run_check(*must_parse(expr), must_json(json));
}

const std::vector<Variable> kVars = {
    {"supplier", ExprType::String}, {"base", ExprType::Number}, {"vat", ExprType::Number},
    {"total", ExprType::Number},     {"paid", ExprType::Bool}, {"status", ExprType::String},
};

TypeCheck types(std::string_view expr) { return check_types(*must_parse(expr), kVars); }

// A single type error, at that column (everything on line 1).
void type_error(std::string_view expr, int col, std::string_view part) {
    const TypeCheck r = types(expr);
    CHECK_EQ(r.errors.size(), std::size_t{1});
    if (r.errors.size() != 1) {
        for (const Error& e : r.errors) std::printf("    `%.*s` → %d:%d %s\n", static_cast<int>(expr.size()), expr.data(), e.line, e.col, e.msg.c_str());
        return;
    }
    const bool ok = r.errors[0].line == 1 && r.errors[0].col == col && contains(r.errors[0].msg, part);
    CHECK(ok);
    if (!ok) {
        std::printf("    `%.*s`: expected 1:%d `%.*s`, got %d:%d `%s`\n", static_cast<int>(expr.size()), expr.data(), col,
                    static_cast<int>(part.size()), part.data(), r.errors[0].line, r.errors[0].col, r.errors[0].msg.c_str());
    }
}

std::string fixture(const std::string& relative) {
    std::ifstream in(std::string(RUDO_ROOT) + "/" + relative, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// A valid flow whose check is replaced.
LoadedStep flow_with_check(const std::string& check_expr) {
    return load_step(
        "flow f step s model=\"m\" prompt=\"{input}\"\n"
        "output = { supplier: string, base: number, paid: bool, status: enum(\"a\", \"b\") }\n"
        "check = " + check_expr + "\n");
}

}  // namespace

// --- evaluation: operator precedence ---

TEST(arithmetic_respects_precedence) {
    CHECK_EQ(ev("2 + 3 * 4"), std::string("14"));
    CHECK_EQ(ev("(2 + 3) * 4"), std::string("20"));
    CHECK_EQ(ev("10 - 4 - 3"), std::string("3"));       // associates to the left
    CHECK_EQ(ev("100 / 10 / 5"), std::string("2"));
    CHECK_EQ(ev("2 * 3 + 4 * 5"), std::string("26"));
    CHECK_EQ(ev("10 / 4"), std::string("2.5"));
    CHECK_EQ(ev("-2 * 3"), std::string("-6"));
    CHECK_EQ(ev("2 * -3"), std::string("-6"));
    CHECK_EQ(ev("- -4"), std::string("4"));
    CHECK_EQ(ev("-(2 + 3)"), std::string("-5"));
}

TEST(logic_respects_precedence) {
    CHECK_EQ(ev("true or false and false"), std::string("true"));      // and before or
    CHECK_EQ(ev("(true or false) and false"), std::string("false"));
    CHECK_EQ(ev("not true or true"), std::string("true"));             // not before or
    CHECK_EQ(ev("not (true or true)"), std::string("false"));
    CHECK_EQ(ev("not 1 < 2"), std::string("false"));                   // not applies to the whole comparison
    CHECK_EQ(ev("not not true"), std::string("true"));
}

TEST(comparisons_go_after_arithmetic) {
    CHECK_EQ(ev("1 + 2 < 4"), std::string("true"));
    CHECK_EQ(ev("2 * 3 == 6"), std::string("true"));
    CHECK_EQ(ev("1 + 1 != 3 - 1"), std::string("false"));
    CHECK_EQ(ev("3 <= 3"), std::string("true"));
    CHECK_EQ(ev("3 >= 4"), std::string("false"));
    CHECK_EQ(ev("1 < 2 and 3 > 2"), std::string("true"));
    CHECK_EQ(ev("(1 < 2) == true"), std::string("true"));   // to compare a result, use parentheses
}

TEST(equality_of_texts_and_bools) {
    CHECK_EQ(ev("\"a\" == \"a\""), std::string("true"));
    CHECK_EQ(ev("\"a\" == \"A\""), std::string("false"));  // case sensitive
    CHECK_EQ(ev("\"a\" != \"b\""), std::string("true"));
    CHECK_EQ(ev("true == true"), std::string("true"));
    CHECK_EQ(ev("true != false"), std::string("true"));
}

TEST(len_counts_characters_not_bytes) {
    CHECK_EQ(ev("len(\"hello\")"), std::string("5"));
    CHECK_EQ(ev("len(\"\")"), std::string("0"));
    CHECK_EQ(ev("len(\"Café Olé\")"), std::string("8"));   // 10 bytes
    CHECK_EQ(ev("len(\"añ€😀\")"), std::string("4"));
    CHECK_EQ(ev("abs(-3.5)"), std::string("3.5"));
    CHECK_EQ(ev("abs(2 - 5)"), std::string("3"));
}

// --- response variables ---

TEST(reads_the_fields_of_the_response) {
    const char* r = R"({"supplier":"Café Sol","base":100,"vat":21,"total":121,"paid":true})";
    CHECK_EQ(ev("base + vat", r), std::string("121"));
    CHECK_EQ(ev("supplier", r), std::string("\"Café Sol\""));
    CHECK_EQ(ev("supplier == \"Café Sol\"", r), std::string("true"));
    CHECK_EQ(ev("len(supplier) == 8", r), std::string("true"));
    CHECK_EQ(ev("paid and total > 100", r), std::string("true"));
    CHECK_EQ(ev("not paid", r), std::string("false"));
}

TEST(the_reference_check_passes_and_fails_as_it_should) {
    const char* rule = "abs(base + vat - total) < 0.01";
    CHECK(check(rule, R"({"base":100,"vat":21,"total":121})").passed());
    CHECK(check(rule, R"({"base":100.004,"vat":21,"total":121})").passed());     // within the tolerance
    CHECK(!check(rule, R"({"base":100,"vat":21,"total":212})").passed());
    CHECK(!check(rule, R"({"base":100.02,"vat":21,"total":121})").passed());     // outside
    CHECK(check(rule, R"({"base":0.1,"vat":0.2,"total":0.3})").passed());        // 0.1+0.2 != 0.3 in binary, but it adds up
}

TEST(equality_of_numbers_is_exact) {
    // That is why amounts use abs(a - b) < 0.01.
    CHECK_EQ(ev("0.1 + 0.2 == 0.3"), std::string("false"));
    CHECK_EQ(ev("abs(0.1 + 0.2 - 0.3) < 0.01"), std::string("true"));
}

// --- the reason of the failure, for the retry ---

TEST(the_failure_reason_is_the_reference_sentence) {
    const CheckOutcome o = check("abs(base + vat - total) < 0.01", R"({"base":100,"vat":21,"total":212})");
    CHECK(o.status == CheckStatus::Failed);
    CHECK_EQ(o.reason, std::string("The check `abs(base + vat - total) < 0.01` failed with base=100, vat=21, total=212"));
}

TEST(the_reason_does_not_repeat_names_and_quotes_texts) {
    const CheckOutcome o = check("supplier == \"X\" and base > 0 and base < 5", R"({"supplier":"Sol","base":50})");
    CHECK(!o.passed());
    CHECK(contains(o.reason, "failed with supplier=\"Sol\", base=50"));
}

TEST(if_it_passes_there_is_no_reason) {
    const CheckOutcome o = check("base > 0", R"({"base":1})");
    CHECK(o.passed());
    CHECK(o.status == CheckStatus::Passed);
    CHECK(o.reason.empty());
}

TEST(a_check_without_fields_also_has_a_reason) {
    const CheckOutcome o = check("1 > 2", "{}");
    CHECK(o.status == CheckStatus::Failed);
    CHECK_EQ(o.reason, std::string("The check `1 > 2` failed"));
}

// --- failing without closing the program ---

TEST(division_by_zero_is_a_failed_check) {
    const CheckOutcome o = check("total / base > 1", R"({"total":10,"base":0})");
    CHECK(!o.passed());
    CHECK(o.status == CheckStatus::Errored);
    CHECK(contains(o.reason, "could not be evaluated (division by zero)"));
    CHECK(contains(o.reason, "total=10, base=0"));
}

TEST(every_way_of_dividing_by_zero) {
    CHECK_EQ(ev("1 / 0"), std::string("ERROR: division by zero"));
    CHECK_EQ(ev("1 / 0.0"), std::string("ERROR: division by zero"));
    CHECK_EQ(ev("1 / -0"), std::string("ERROR: division by zero"));
    CHECK_EQ(ev("1 / (2 - 2)"), std::string("ERROR: division by zero"));
    CHECK_EQ(ev("0 / 0"), std::string("ERROR: division by zero"));
    CHECK_EQ(ev("a / b", R"({"a":1,"b":0})"), std::string("ERROR: division by zero"));
    CHECK_EQ(ev("0 / 5"), std::string("0"));  // a zero numerator is fine
}

TEST(and_and_or_do_not_evaluate_what_is_not_needed) {
    const char* r = R"({"a":1,"b":0})";
    // With the guard, the division never runs.
    CHECK_EQ(ev("b != 0 and a / b > 1", r), std::string("false"));
    CHECK_EQ(ev("b == 0 or a / b > 1", r), std::string("true"));
    CHECK(check("b != 0 and a / b > 1", r).status == CheckStatus::Failed);   // it fails, it does not blow up
    // Without the guard, it does.
    CHECK_EQ(ev("a / b > 1 and b != 0", r), std::string("ERROR: division by zero"));
}

TEST(an_overflow_is_an_error_and_not_an_infinity) {
    const CheckOutcome o = check("a * 10 > 0", R"({"a":1e308})");
    CHECK(o.status == CheckStatus::Errored);
    CHECK(contains(o.reason, "is not a finite number"));
    CHECK(check("a * a < 1", R"({"a":1e200})").status == CheckStatus::Errored);
}

TEST(missing_fields_or_of_another_type_break_nothing) {
    const CheckOutcome missing = check("total > 0", R"({"base":1})");
    CHECK(missing.status == CheckStatus::Errored);
    CHECK(contains(missing.reason, "missing field `total` in the response"));
    CHECK(contains(missing.reason, "total=(missing)"));

    const CheckOutcome wrong_type = check("total + 1 > 0", R"({"total":"121"})");   // a text where a number was expected
    CHECK(wrong_type.status == CheckStatus::Errored);
    CHECK(contains(wrong_type.reason, "expected a number"));

    CHECK(check("x > 0", R"({"x":null})").status == CheckStatus::Errored);
    CHECK(check("x > 0", R"({"x":[1]})").status == CheckStatus::Errored);
    CHECK(check("x > 0", "[1,2]").status == CheckStatus::Errored);            // the response is not even an object
}

TEST(an_expression_that_does_not_give_true_or_false_is_an_error) {
    // Type checking at load time normally prevents this; here it is skipped on purpose.
    const CheckOutcome o = check("1 + 2", "{}");
    CHECK(o.status == CheckStatus::Errored);
    CHECK(contains(o.reason, "does not give true or false"));
}

TEST(a_very_deep_tree_does_not_bring_the_evaluator_down) {
    // The parser limits the depth to 64: the maximum allowed is evaluated without trouble.
    std::string e(static_cast<std::size_t>(kMaxExprDepth), '(');
    e += "1 < 2";
    e += std::string(static_cast<std::size_t>(kMaxExprDepth), ')');
    CHECK_EQ(ev(e), std::string("true"));
}

// --- types at load time ---

TEST(well_typed_expressions) {
    CHECK(types("abs(base + vat - total) < 0.01").errors.empty());
    CHECK(types("supplier == \"x\" and paid").errors.empty());
    CHECK(types("status == \"a\"").errors.empty());               // an enum is a text
    CHECK(types("len(supplier) > 3 or not paid").errors.empty());
    CHECK(types("paid == true").errors.empty());
    CHECK(types("paid == (base > 1)").errors.empty());
    CHECK(types("base * 2 + vat / 3 >= -total").errors.empty());

    CHECK(types("base + 1").type == ExprType::Number);
    CHECK(types("base > 1").type == ExprType::Bool);
    CHECK(types("supplier").type == ExprType::String);
    CHECK(types("len(supplier)").type == ExprType::Number);
}

TEST(comparing_a_text_with_a_number_is_an_error) {
    type_error("supplier > 3", 10, "`>` needs numbers, but the left side is a text");
    type_error("3 < supplier", 3, "`<` needs numbers, but the right side is a text");
    type_error("supplier == 3", 10, "`==` compares values of the same type, but this compares a text with a number");
    type_error("paid != base", 6, "`!=` compares values of the same type, but this compares a true/false value with a number");
}

TEST(type_errors_in_operations) {
    type_error("base + supplier > 0", 6, "`+` needs numbers, but the right side is a text");
    type_error("supplier * 2 > 0", 10, "`*` needs numbers, but the left side is a text");
    type_error("base and vat", 6, "`and` needs true/false values, but the left side is a number and the right side is a number");
    type_error("paid or 1", 6, "`or` needs true/false values, but the right side is a number");
    type_error("not base", 1, "`not` needs a true/false value, but this is a number");
    type_error("-supplier < 0", 1, "`-` needs a number, but this is a text");
    type_error("abs(supplier) > 1", 1, "`abs` needs a number, but this is a text");
    type_error("len(base) > 1", 1, "`len` needs a text, but this is a number");
}

TEST(two_lists_cannot_be_compared) {
    const auto errors = [](const std::string& check) {
        return load_program("flow f\nstep a\n  model = \"m\"\n  prompt = \"{input}\"\n  output = { x: list(string, 3), y: list(string, 3) }\n  check = " + check + "\n").diagnostics;
    };
    CHECK(errors("len(x) == len(y)").empty());
    for (const char* op : {"==", "!="}) {
        const auto found = errors(std::string("x ") + op + " y");
        CHECK_EQ(found.size(), std::size_t{1});
        CHECK(!found.empty() && !found[0].warning && found[0].msg.find("cannot compare lists") != std::string::npos);
    }
}

TEST(an_unknown_name_does_not_cause_follow_up_errors) {
    type_error("totl > 0", 1, "`totl` does not exist in output (available: supplier, base, vat, total, paid, status)");
    type_error("abs(base + vat - totl) < 0.01", 18, "`totl` does not exist");
    type_error("not totl", 5, "`totl` does not exist");

    const TypeCheck two = types("totl + supplier > 0");  // one for the name, another for the type of the side that is known
    CHECK_EQ(two.errors.size(), std::size_t{2});
}

// --- integration with .flow files ---

TEST(validate_rejects_a_badly_typed_check) {
    const LoadedStep l = flow_with_check("supplier > 3");
    CHECK(!l.ok());
    CHECK_EQ(l.diagnostics.size(), std::size_t{1});
    if (l.diagnostics.size() == 1) {
        CHECK_EQ(l.diagnostics[0].line, 3);
        CHECK_EQ(l.diagnostics[0].col, 18);
        CHECK(contains(l.diagnostics[0].msg, "`>` needs numbers, but the left side is a text"));
    }
}

TEST(a_check_must_give_true_or_false) {
    const LoadedStep l = flow_with_check("base + 1");
    CHECK(!l.ok());
    CHECK_EQ(l.diagnostics.size(), std::size_t{1});
    if (l.diagnostics.size() == 1) {
        CHECK_EQ(l.diagnostics[0].line, 3);
        CHECK_EQ(l.diagnostics[0].col, 9);  // where the expression starts
        CHECK(contains(l.diagnostics[0].msg, "`check` must give true or false, but this expression gives a number"));
        CHECK(contains(l.diagnostics[0].msg, "is a comparison missing"));
    }
    CHECK(!flow_with_check("supplier").ok());      // a text is not valid either
    CHECK(flow_with_check("paid").ok());          // a bool field is
    CHECK(flow_with_check("true").ok());
    CHECK(flow_with_check("status == \"a\" or base > 0").ok());
}

TEST(the_example_files_with_type_errors) {
    const LoadedStep a = load_step(fixture("tests/fixtures/broken/e11_text_compared_with_number.flow"));
    CHECK(!a.ok());
    CHECK_EQ(a.diagnostics.size(), std::size_t{1});
    if (a.diagnostics.size() == 1) {
        CHECK(a.diagnostics[0].line == 11 && a.diagnostics[0].col == 22);
        CHECK(contains(a.diagnostics[0].msg, "`>` needs numbers, but the left side is a text"));
    }
    const LoadedStep b = load_step(fixture("tests/fixtures/broken/e12_check_without_comparison.flow"));
    CHECK(!b.ok());
    CHECK_EQ(b.diagnostics.size(), std::size_t{1});
    if (b.diagnostics.size() == 1) {
        CHECK(b.diagnostics[0].line == 11 && b.diagnostics[0].col == 13);
        CHECK(contains(b.diagnostics[0].msg, "`check` must give true or false, but this expression gives a number"));
    }
}

TEST(invoices_flow_is_still_valid_and_its_check_works) {
    const LoadedStep l = load_step(fixture("tests/fixtures/invoices.flow"));
    CHECK(l.ok());
    if (!l.ok()) return;
    const Expr& rule = *l.flow->step.check;
    CHECK(run_check(rule, must_json(R"({"supplier":"X","base":100,"vat":21,"total":121})")).passed());
    CHECK_EQ(run_check(rule, must_json(R"({"supplier":"X","base":100,"vat":21,"total":212})")).reason,
             std::string("The check `abs(base + vat - total) < 0.01` failed with base=100, vat=21, total=212"));
}

// --- writing the expression back ---

TEST(format_expr_keeps_the_meaning) {
    const char* samples[] = {
        "abs(base + vat - total) < 0.01", "a + b * c", "(a + b) * c", "a - (b - c)", "a - b - c", "a / (b * c)",
        "a / b * c", "-(a + b)", "-a * b", "a * -b", "- -a", "not (a and b)", "not a and b", "not a == b",
        "a or b and c", "(a or b) and c", "a and (b or c)", "len(s) > 3 and s != \"x\"", "(a < b) == (c < d)",
        "a == (b == c)", "abs(abs(a - b))", "\"table\\\"two\" == s", "a + (b + c)", "((a))",
    };
    for (const char* s : samples) {
        const std::string once = format_expr(*must_parse(s));
        CHECK_EQ(show(*must_parse(once)), show(*must_parse(s)));   // same tree
        CHECK_EQ(format_expr(*must_parse(once)), once);            // and it is already stable
    }
}

TEST(format_expr_uses_only_the_needed_parentheses) {
    CHECK_EQ(format_expr(*must_parse("abs(base+vat-total)<0.01")), std::string("abs(base + vat - total) < 0.01"));
    CHECK_EQ(format_expr(*must_parse("(a*b)+c")), std::string("a * b + c"));
    CHECK_EQ(format_expr(*must_parse("a-(b-c)")), std::string("a - (b - c)"));
    CHECK_EQ(format_expr(*must_parse("((a))")), std::string("a"));
    CHECK_EQ(format_expr(*must_parse("not(a and b)")), std::string("not (a and b)"));
    CHECK_EQ(format_expr(*must_parse("-(a+b)")), std::string("-(a + b)"));
}

int main() { return minitest::run_all(); }
