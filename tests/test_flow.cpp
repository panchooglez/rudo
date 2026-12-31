// Tests: lexer, expressions, .flow files and JSON Schema.
#include <fstream>
#include <iterator>
#include <string>

#include "support.hpp"
#include "lang/template.hpp"
#include "core/json.hpp"
#include "minitest.hpp"
#include "lang/schema.hpp"

using namespace rudo;

namespace {

// Fill in a prompt with the text of an input.
std::string render_prompt(std::string_view prompt, std::string_view input) {
    return render_template(prompt, [&](const std::string& name) -> std::optional<std::string> {
        if (name == "input") return std::string(input);
        return std::nullopt;
    });
}

std::string fixture(const std::string& relative) {
    std::ifstream in(std::string(RUDO_ROOT) + "/" + relative, std::ios::binary);
    if (!in) {
        std::printf("    cannot open %s\n", relative.c_str());
        ++minitest::failures_in_current();
    }
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// A minimal valid flow, to break it one piece at a time.
const std::string kOk = R"(flow f
step s
  model  = "m"
  prompt = "Document: {input}"
  output = { total: number }
  check  = total > 0
)";

int count_errors(const LoadedStep& l) {
    int n = 0;
    for (const Diagnostic& d : l.diagnostics) n += !d.warning;
    return n;
}

// Is there a diagnostic at that position whose message contains `part`?
bool has(const LoadedStep& l, int line, int col, std::string_view part, bool warning = false) {
    for (const Diagnostic& d : l.diagnostics) {
        if (d.line == line && d.col == col && d.warning == warning && contains(d.msg, part)) return true;
    }
    return false;
}

// Checks that `text` fails with exactly one error, at that position.
void expect_one_error(const std::string& text, int line, int col, std::string_view part) {
    const LoadedStep l = load_step(text);
    CHECK(!l.ok());
    CHECK_EQ(count_errors(l), 1);
    const bool found = has(l, line, col, part);
    CHECK(found);
    if (!found) {
        std::printf("    expected %d:%d with `%.*s`; got:\n", line, col, static_cast<int>(part.size()), part.data());
        for (const Diagnostic& d : l.diagnostics) std::printf("      %d:%d %s\n", d.line, d.col, d.msg.c_str());
    }
}

std::string shown(std::string_view expr) {
    auto e = parse_expr_text(expr);
    if (!e) {
        std::printf("    `%.*s` could not be read: %s\n", static_cast<int>(expr.size()), expr.data(), e.error().msg.c_str());
        ++minitest::failures_in_current();
        return "";
    }
    return show(**e);
}

void expr_error(std::string_view expr, int line, int col, std::string_view part) {
    auto e = parse_expr_text(expr);
    CHECK(!e.has_value());
    if (e) return;
    const bool ok = e.error().line == line && e.error().col == col && contains(e.error().msg, part);
    CHECK(ok);
    if (!ok) {
        std::printf("    `%.*s`: expected %d:%d `%.*s`, got %d:%d `%s`\n", static_cast<int>(expr.size()), expr.data(),
                    line, col, static_cast<int>(part.size()), part.data(), e.error().line, e.error().col,
                    e.error().msg.c_str());
    }
}

}  // namespace

// === Lexer ====================================================================

TEST(lexer_positions_and_comments) {
    auto t = lex("flow x # a comment\n  step");
    CHECK(t.has_value());
    if (!t) return;
    CHECK_EQ(t->size(), std::size_t{4});
    CHECK_EQ((*t)[0].text, std::string("flow"));
    CHECK(((*t)[1].line == 1 && (*t)[1].col == 6));
    CHECK(((*t)[2].line == 2 && (*t)[2].col == 3));
    CHECK((*t)[3].kind == Tok::End);
}

TEST(lexer_symbols_of_one_and_two_characters) {
    auto t = lex("< <= > >= == != = + - * / ( ) { } , :");
    CHECK(t.has_value());
    if (!t) return;
    const char* expected[] = {"<", "<=", ">", ">=", "==", "!=", "=", "+", "-", "*", "/", "(", ")", "{", "}", ",", ":"};
    CHECK_EQ(t->size(), std::size(expected) + 1);
    for (std::size_t i = 0; i < std::size(expected) && i < t->size(); ++i) CHECK_EQ((*t)[i].text, std::string(expected[i]));
}

TEST(lexer_numbers) {
    auto t = lex("12 0.01");
    CHECK(t.has_value());
    if (!t) return;
    CHECK((*t)[0].integer);
    CHECK_EQ((*t)[0].number, 12.0);
    CHECK(!(*t)[1].integer);
    CHECK_EQ((*t)[1].number, 0.01);
    CHECK_EQ((*t)[1].text, std::string("0.01"));
}

TEST(lexer_strings_with_escapes) {
    auto t = lex(R"("a\"b\\c\nd\te")");
    CHECK(t.has_value());
    if (t) CHECK_EQ((*t)[0].text, std::string("a\"b\\c\nd\te"));
}

TEST(lexer_multi_line_text) {
    auto t = lex("a = \"\"\"\nhello\n{input}\n\"\"\" b");
    CHECK(t.has_value());
    if (!t) return;
    CHECK((*t)[2].kind == Tok::Text);
    CHECK_EQ((*t)[2].text, std::string("hello\n{input}\n"));  // the first line break does not count
    CHECK(((*t)[2].text_line == 2 && (*t)[2].text_col == 1));
    CHECK_EQ((*t)[3].text, std::string("b"));
    CHECK(((*t)[3].line == 4 && (*t)[3].col == 5));  // the lines of the text are counted
}

TEST(lexer_text_on_the_same_line_with_a_comment_inside) {
    auto t = lex("\"\"\"hello # not a comment\"\"\"");
    CHECK(t.has_value());
    if (!t) return;
    CHECK_EQ((*t)[0].text, std::string("hello # not a comment"));
    CHECK(((*t)[0].text_line == 1 && (*t)[0].text_col == 4));
}

TEST(lexer_accepts_windows_files_and_bom) {
    auto t = lex("\xEF\xBB\xBF" "x = \"\"\"\r\nhello\r\n\"\"\"\r\ny");
    CHECK(t.has_value());
    if (!t) return;
    CHECK(((*t)[0].line == 1 && (*t)[0].col == 1));
    CHECK_EQ((*t)[2].text, std::string("hello\n"));
    CHECK_EQ((*t)[3].text, std::string("y"));
}

TEST(lexer_errors_with_position) {
    struct Case { const char* src; int line, col; const char* part; };
    const Case cases[] = {
        {"\"abc", 1, 1, "unterminated string"},
        {"x = \"abc\n\"", 1, 5, "unterminated string"},
        {"\"\"\"abc", 1, 1, "unterminated multi-line text"},
        {"\"a\\qb\"", 1, 3, "invalid escape `\\q`"},
        {"a ? b", 1, 3, "unexpected character '?'"},
        {"1.", 1, 2, "digit after the decimal point"},
        {"a && b", 1, 3, "use `and`"},
        {"a || b", 1, 3, "use `or`"},
        {"a ! b", 1, 3, "`not`"},
        {"\n\n  @", 3, 3, "unexpected character '@'"},
        {"x = \"\xC3\xA9\" \xC3\xA9", 1, 10, "byte 0xc3"},
    };
    for (const Case& c : cases) {
        auto t = lex(c.src);
        CHECK(!t.has_value());
        if (t) continue;
        const bool ok = t.error().line == c.line && t.error().col == c.col && contains(t.error().msg, c.part);
        CHECK(ok);
        if (!ok) std::printf("    `%s`: got %d:%d `%s`\n", c.src, t.error().line, t.error().col, t.error().msg.c_str());
    }
}

// --- expressions ---

TEST(expr_operator_precedence) {
    CHECK_EQ(shown("a + b * c"), std::string("(+ a (* b c))"));
    CHECK_EQ(shown("a * b + c"), std::string("(+ (* a b) c)"));
    CHECK_EQ(shown("a - b - c"), std::string("(- (- a b) c)"));  // associates to the left
    CHECK_EQ(shown("a / b * c"), std::string("(* (/ a b) c)"));
    CHECK_EQ(shown("(a + b) * c"), std::string("(* (+ a b) c)"));
    CHECK_EQ(shown("-a * b"), std::string("(* (- a) b)"));
    CHECK_EQ(shown("a * -b"), std::string("(* a (- b))"));
    CHECK_EQ(shown("--a"), std::string("(- (- a))"));
}

TEST(expr_logic_and_comparisons) {
    CHECK_EQ(shown("not a and b or c"), std::string("(or (and (not a) b) c)"));
    CHECK_EQ(shown("a or b and c"), std::string("(or a (and b c))"));
    CHECK_EQ(shown("not not a"), std::string("(not (not a))"));
    CHECK_EQ(shown("a + 1 < b * 2"), std::string("(< (+ a 1) (* b 2))"));
    CHECK_EQ(shown("a == \"x\" and b != 2"), std::string("(and (== a \"x\") (!= b 2))"));
    CHECK_EQ(shown("true or false"), std::string("(or true false)"));
}

TEST(expr_functions_and_the_reference_check) {
    CHECK_EQ(shown("len(name) > 3"), std::string("(> (len name) 3)"));
    CHECK_EQ(shown("abs(base + vat - total) < 0.01"), std::string("(< (abs (- (+ base vat) total)) 0.01)"));
    CHECK_EQ(shown("abs(abs(a))"), std::string("(abs (abs a))"));
}

TEST(expr_errors_with_position) {
    expr_error("a < b < c", 1, 7, "comparisons cannot be chained");
    expr_error("a <= b == c", 1, 8, "comparisons cannot be chained");
    expr_error("foo(x)", 1, 1, "`foo` is not a function");
    expr_error("abs x", 1, 5, "expected '('");
    expr_error("(a + b", 1, 7, "expected ')' to close the '(' at 1:1");
    expr_error("abs(a", 1, 6, "expected ')' to close the '(' at 1:4");
    expr_error("a +", 1, 4, "expected a value");
    expr_error("a + * b", 1, 5, "expected a value, found '*'");
    expr_error("a and and b", 1, 7, "expected a value");
    expr_error("a b", 1, 3, "unexpected `b`");
    expr_error("", 1, 1, "expected a value");
    expr_error("a + ", 1, 5, "expected a value");
}

TEST(expr_limits_nesting) {
    const auto nested = [](int n) { return std::string(static_cast<std::size_t>(n), '(') + "a" + std::string(static_cast<std::size_t>(n), ')'); };
    CHECK(parse_expr_text(nested(kMaxExprDepth)).has_value());
    expr_error(nested(kMaxExprDepth + 1), 1, kMaxExprDepth + 1, "nested too deeply");
    CHECK(!parse_expr_text(nested(100000)).has_value());  // must not exhaust the stack

    std::string nots;
    for (int i = 0; i < 100000; ++i) nots += "not ";
    CHECK(!parse_expr_text(nots + "a").has_value());
}

TEST(expr_keeps_the_position_of_every_identifier) {
    auto e = parse_expr_text("abs(base + vat - total)");
    CHECK(e.has_value());
    if (!e) return;
    // abs → arg (-) → [(+ base vat), total]
    const Expr& minus = *(*e)->args[0];
    CHECK_EQ(minus.args[1]->text, std::string("total"));
    CHECK_EQ(minus.args[1]->col, 18);
    CHECK_EQ(minus.args[0]->args[0]->col, 5);
}

// --- .flow files ---

TEST(loads_the_reference_invoices_flow) {
    const LoadedStep l = load_step(fixture("tests/fixtures/invoices.flow"));
    CHECK(l.ok());
    CHECK(l.diagnostics.empty());
    if (!l.ok()) return;
    const OneStep& f = *l.flow;
    CHECK_EQ(f.name, std::string("invoices"));
    CHECK_EQ(f.step.name, std::string("data"));
    CHECK_EQ(f.step.model, std::string("qwen3:4b-instruct"));
    CHECK_EQ(f.step.prompt,
             std::string("Extract the data of this invoice. Do not compute anything: copy what appears.\n\n{input}\n"));
    CHECK_EQ(f.step.output.size(), std::size_t{4});
    CHECK_EQ(f.step.output[0].name, std::string("supplier"));
    CHECK(f.step.output[0].type == FieldType::String);
    CHECK(f.step.output[3].type == FieldType::Number);
    CHECK(f.step.check != nullptr);
    if (f.step.check) CHECK_EQ(show(*f.step.check), std::string("(< (abs (- (+ base vat) total)) 0.01)"));
    CHECK_EQ(f.step.retry, 2);
    CHECK_EQ(f.step.ctx, 4096);       // default value
    CHECK_EQ(f.step.max_out, 512);    // default value
}

TEST(the_positions_of_the_output_fields_are_kept) {
    const LoadedStep l = load_step(fixture("tests/fixtures/invoices.flow"));
    CHECK(l.ok());
    if (!l.ok()) return;
    CHECK(l.flow->step.line == 3 && l.flow->step.col == 6);
    CHECK(l.flow->step.output[1].line == 10 && l.flow->step.output[1].col == 33);  // `base`
}

TEST(a_minimal_flow_is_valid_and_uses_the_defaults) {
    const LoadedStep l = load_step(kOk);
    CHECK(l.ok());
    CHECK(l.diagnostics.empty());
    if (l.ok()) {
        CHECK_EQ(l.flow->step.retry, 0);
        CHECK_EQ(l.flow->step.ctx, kDefaultCtx);
    }
}

TEST(fields_go_in_any_order_and_the_layout_is_free) {
    const LoadedStep l = load_step(
        "# header\nflow f step s retry=1 check=total>0 output={total:number}\n"
        "prompt=\"{input}\" # comment\nmodel=\"m\" ctx = 2048 max_out=100");
    CHECK(l.ok());
    if (l.ok()) {
        CHECK_EQ(l.flow->step.retry, 1);
        CHECK_EQ(l.flow->step.ctx, 2048);
        CHECK_EQ(l.flow->step.max_out, 100);
    }
}

TEST(windows_files_and_files_with_bom_load_the_same) {
    std::string crlf;
    for (char c : fixture("tests/fixtures/invoices.flow")) {
        if (c == '\n') crlf += '\r';
        crlf += c;
    }
    const LoadedStep a = load_step(crlf);
    CHECK(a.ok());
    const LoadedStep b = load_step("\xEF\xBB\xBF" + crlf);
    CHECK(b.ok());
    if (a.ok()) CHECK_EQ(a.flow->step.prompt.find('\r'), std::string::npos);
}

TEST(output_accepts_the_four_types_and_generates_the_json_schema) {
    const LoadedStep l = load_step(
        "flow f step s model=\"m\" prompt=\"{input}\"\n"
        "output = { name: string, amount: number, paid: bool, status: enum(\"open\", \"closed\") }\n"
        "check = amount > 0");
    CHECK(l.ok());
    if (!l.ok()) {
        for (const Diagnostic& d : l.diagnostics) std::printf("    %d:%d %s\n", d.line, d.col, d.msg.c_str());
        return;
    }
    const Json schema = to_json_schema(l.flow->step.output);
    auto expected = parse(
        R"({"type":"object","properties":{"name":{"type":"string"},"amount":{"type":"number"},"paid":{"type":"boolean"},"status":{"type":"string","enum":["open","closed"]}},"required":["name","amount","paid","status"],"additionalProperties":false})");
    CHECK(expected.has_value());
    if (expected) CHECK_EQ(schema, *expected);
}

TEST(the_invoices_schema_is_the_one_ollama_expects) {
    const LoadedStep l = load_step(fixture("tests/fixtures/invoices.flow"));
    CHECK(l.ok());
    if (!l.ok()) return;
    CHECK_EQ(dump(to_json_schema(l.flow->step.output)),
             std::string(R"({"type":"object","properties":{"supplier":{"type":"string"},"base":{"type":"number"},"vat":{"type":"number"},"total":{"type":"number"}},"required":["supplier","base","vat","total"],"additionalProperties":false})"));
}

TEST(render_prompt_replaces_input_and_literal_braces) {
    CHECK_EQ(render_prompt("a {input} b", "DOC"), std::string("a DOC b"));
    CHECK_EQ(render_prompt("{{input}}", "DOC"), std::string("{input}"));
    CHECK_EQ(render_prompt("json: {{\"a\": 1}} and {input}", "X"), std::string("json: {\"a\": 1} and X"));
    // What the document carries is not interpreted again.
    CHECK_EQ(render_prompt("{input} {input}", "{input} {{ }}"), std::string("{input} {{ }} {input} {{ }}"));
    CHECK_EQ(render_prompt("no placeholders", "DOC"), std::string("no placeholders"));
}

// --- the files broken on purpose ---

TEST(ten_broken_files_give_ten_clear_errors) {
    struct Case { const char* file; int line, col; const char* part; };
    const Case cases[] = {
        {"e01_misspelled_identifier", 11, 30, "`totl` does not exist in output (available: supplier, base, vat, total)"},
        {"e02_unknown_field", 4, 3, "field `modle` is unknown (valid fields: model, prompt, output, check, retry, ctx, max_out"},
        {"e03_missing_model", 3, 6, "missing field `model` in step `data`"},
        {"e04_prompt_without_input", 5, 13, "the prompt does not contain {input}"},
        {"e05_unescaped_braces", 6, 44, "`{\"total\": 0}` is not a valid placeholder"},
        {"e06_unknown_type", 10, 39, "type `float` is unknown (valid types: string, number, bool, enum(\"a\", \"b\"), list(string, 8)"},
        {"e07_unterminated_string", 4, 13, "unterminated string"},
        {"e08_unclosed_parenthesis", 12, 3, "expected ')' to close the '(' at 11:16, found `retry`"},
        {"e09_retry_not_integer", 12, 13, "`retry` expects an integer (found 2.5)"},
        {"e10_repeated_field", 5, 3, "field `model` is repeated (already defined on line 4)"},
    };
    for (const Case& c : cases) {
        std::printf("    %s\n", c.file);
        expect_one_error(fixture(std::string("tests/fixtures/broken/") + c.file + ".flow"), c.line, c.col, c.part);
    }
}

// --- more validation ---

TEST(without_check_it_is_valid_but_warns) {
    const LoadedStep l = load_step("flow f\nstep s\n model=\"m\" prompt=\"{input}\" output={total: number}\n");
    CHECK(l.ok());
    CHECK_EQ(l.diagnostics.size(), std::size_t{1});
    CHECK(has(l, 2, 6, "has no `check`", true));
}

TEST(a_step_that_only_chooses_needs_no_check) {
    const LoadedStep l = load_step("flow f\nstep s\n model=\"m\" prompt=\"{input}\" output={kind: enum(\"a\",\"b\"), urgent: bool}\n");
    CHECK(l.ok());
    CHECK(l.diagnostics.empty());
}

TEST(reports_everything_missing_at_once) {
    const LoadedStep l = load_step("flow f\nstep s\n");
    CHECK(!l.ok());
    CHECK_EQ(count_errors(l), 3);
    CHECK(has(l, 2, 6, "missing field `model`"));
    CHECK(has(l, 2, 6, "missing field `prompt`"));
    CHECK(has(l, 2, 6, "missing field `output`"));
}

TEST(reports_several_errors_at_once_and_sorted) {
    const LoadedStep l = load_step(
        "flow f\nstep s\n  model = \"\"\n  prompt = \"no placeholder\"\n  output = { total: number }\n"
        "  check = totl > 0 and foo < 1\n  retry = -1\n");
    CHECK(!l.ok());
    CHECK_EQ(count_errors(l), 5);
    CHECK(has(l, 3, 11, "`model` cannot be empty"));
    CHECK(has(l, 4, 12, "the prompt does not contain {input}"));
    CHECK(has(l, 6, 11, "`totl` does not exist in output (available: total)"));
    CHECK(has(l, 6, 24, "`foo` does not exist in output"));
    CHECK(has(l, 7, 11, "cannot be negative"));
    for (std::size_t i = 1; i < l.diagnostics.size(); ++i) {  // sorted by line
        CHECK(l.diagnostics[i - 1].line <= l.diagnostics[i].line);
    }
}

TEST(temperature_is_a_decimal_between_0_and_2) {
    CHECK_EQ(load_step(kOk).flow->step.temperature, 0.0);
    CHECK_EQ(load_step(kOk + "  temperature = 0.8\n").flow->step.temperature, 0.8);
    CHECK_EQ(load_step(kOk + "  temperature = 1\n").flow->step.temperature, 1.0);
    expect_one_error(kOk + "  temperature = 2.5\n", 7, 17, "`temperature` must be between 0 and 2 (found 2.5)");
    CHECK(!load_step(kOk + "  temperature = \"high\"\n").ok());
    CHECK(!load_step("flow f\nstep a\n  exec = \"x\"\n  effects = pure\n  temperature = 1\n  output = { n: number }\n  check = n > 0\n").ok());
}

TEST(validates_the_numbers_of_ctx_max_out_and_retry) {
    expect_one_error(kOk + "  ctx = 0\n", 7, 9, "`ctx` must be greater than 0");
    expect_one_error(kOk + "  max_out = 0\n", 7, 13, "`max_out` must be greater than 0");
    expect_one_error(kOk + "  retry = -1\n", 7, 11, "`retry` cannot be negative");
    expect_one_error(kOk + "  retry = 99999999999\n", 7, 11, "too large");
    expect_one_error(kOk + "  ctx = 100\n  max_out = 200\n", 8, 13, "max_out (200) must be less than ctx (100)");
    expect_one_error(kOk + "  max_out = 5000\n", 7, 13, "max_out (5000) must be less than ctx (4096)");
    expect_one_error(kOk + "  ctx = 300\n", 7, 9, "max_out (512) must be less than ctx (300)");
    CHECK(load_step(kOk + "  ctx = 8192\n  max_out = 1024\n").ok());
}

TEST(syntax_errors_of_the_file) {
    expect_one_error("", 1, 1, "the file is empty");
    expect_one_error("   # just a comment\n", 2, 1, "the file is empty");
    expect_one_error("step s", 1, 1, "must start with `flow <name>`");
    expect_one_error("flow", 1, 5, "expected the name of the flow");
    expect_one_error("flow f", 1, 7, "expected `step <name>`");
    expect_one_error("flow f step", 1, 12, "expected the name of the step");
    expect_one_error("flow f step s model \"m\"", 1, 21, "expected '=' after `model`");
    expect_one_error("flow f step s model = 3", 1, 23, "`model` expects a quoted text");
    expect_one_error("flow f step s prompt = 3", 1, 24, "`prompt` expects a quoted text");
    expect_one_error("flow f step s retry = \"2\"", 1, 23, "`retry` expects an integer");
    expect_one_error("flow f step s 7 = 1", 1, 15, "expected a field name");
    expect_one_error("flow f step s check =\n retry = 2", 2, 2, "is the expression missing on the previous line");
}

TEST(errors_in_output) {
    const auto with_output = [](const std::string& out) {
        return "flow f step s model=\"m\" prompt=\"{input}\" check=true\n" + out;
    };
    expect_one_error(with_output("output = {}"), 2, 11, "needs at least one field");
    expect_one_error(with_output("output = total"), 2, 10, "`output` expects a list in braces");
    expect_one_error(with_output("output = { total: number, }"), 2, 27, "expected a field name, found '}'");
    expect_one_error(with_output("output = { total number }"), 2, 18, "expected ':' after `total`");
    expect_one_error(with_output("output = { total: }"), 2, 19, "expected a type");
    expect_one_error(with_output("output = { total: int }"), 2, 19, "type `int` is unknown");
    expect_one_error(with_output("output = { a: number b: number }"), 2, 22, "expected ',' or '}'");
    expect_one_error(with_output("output = { total: number, total: string }"), 2, 27,
                     "field `total` is repeated in `output` (already defined on line 2)");
    expect_one_error(with_output("output = { and: number }"), 2, 12, "reserved word");
    expect_one_error(with_output("output = { e: enum }"), 2, 20, "expected '(' after `enum`");
    expect_one_error(with_output("output = { e: enum() }"), 2, 20, "`enum` expects quoted values");
    expect_one_error(with_output("output = { e: enum(a) }"), 2, 20, "`enum` expects quoted values");
    expect_one_error(with_output("output = { e: enum(\"a\" \"b\") }"), 2, 24, "expected ',' or ')'");
    expect_one_error(with_output("output = { e: enum(\"a\", \"a\") }"), 2, 25, "value `a` is repeated in the enum");
}

TEST(validates_the_placeholders_of_the_prompt) {
    const auto with_prompt = [](const std::string& p) {
        return "flow f step s model=\"m\" output={total: number} check=total>0\nprompt = " + p;
    };
    CHECK(load_step(with_prompt("\"{{ok}} and {input}\"")).ok());                   // escaped braces
    CHECK(load_step(with_prompt("\"{input} and {input}\"")).ok());                  // repeating {input} is fine
    expect_one_error(with_prompt("\"{foo} {input}\""), 2, 10, "`{foo}` is not a valid placeholder");
    expect_one_error(with_prompt("\"} {input}\""), 2, 10, "stray `}` brace");
    expect_one_error(with_prompt("\"{input} {\""), 2, 10, "unclosed `{` brace");
    expect_one_error(with_prompt("\"nothing\""), 2, 10, "does not contain {input}");
    // In a multi-line text, the position is that of the exact character.
    expect_one_error(with_prompt("\"\"\"\none\ntwo {bad}\n{input}\"\"\""), 4, 5, "`{bad}`");
}

TEST(the_names_in_check_are_verified_against_output_even_if_it_comes_later) {
    CHECK(load_step("flow f step s check = a + b > 0 model=\"m\" prompt=\"{input}\" output = { a: number, b: number }").ok());
    expect_one_error("flow f step s check = a + c > 0 model=\"m\" prompt=\"{input}\" output = { a: number, b: number }", 1, 27,
                     "`c` does not exist in output (available: a, b)");
}

int main() { return minitest::run_all(); }
