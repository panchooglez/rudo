// Property tests and fuzzing: instead of hand-written examples, thousands of inputs
// generated with a fixed seed (always the same ones, so a failure repeats).
//
// Each property states something that must hold for ANY input:
//   - JSON: writing and reading gives the same; no broken input brings the program down.
//   - Expressions: the evaluator matches an independent reference computation.
//   - .flow: no mangled text brings the loader down, and "valid" and "has a flow" agree.
//   - Resuming: cutting the output file at ANY byte neither loses nor invents records.
//   - Engine: with any sequence of model responses, the retries and the verdict add up.
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

#include "core/text.hpp"
#include "support.hpp"
#include "platform/files.hpp"
#include "minitest.hpp"

using namespace rudo;

namespace {

// xorshift64*: deterministic and good enough to generate test data.
struct Rng {
    std::uint64_t s;
    explicit Rng(std::uint64_t seed) : s(seed ? seed : 88172645463325252ull) {}
    std::uint64_t next() {
        s ^= s >> 12;
        s ^= s << 25;
        s ^= s >> 27;
        return s * 2685821657736338717ull;
    }
    int below(int n) { return static_cast<int>(next() % static_cast<std::uint64_t>(n)); }
    bool chance(int percent) { return below(100) < percent; }
};

void append_utf8(std::string& out, char32_t cp) {
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

std::string random_string(Rng& r) {
    std::string s;
    const int n = r.below(12);
    for (int i = 0; i < n; ++i) {
        char32_t cp;
        switch (r.below(6)) {
            case 0: cp = static_cast<char32_t>(r.below(32)); break;                       // control characters
            case 1: cp = r.chance(50) ? U'"' : U'\\'; break;                              // what gets escaped
            case 2: cp = static_cast<char32_t>(0x20 + r.below(0x5F)); break;              // ASCII
            case 3: cp = static_cast<char32_t>(0xA0 + r.below(0x500)); break;             // accents, Greek…
            case 4: cp = static_cast<char32_t>(0x4E00 + r.below(0x500)); break;           // CJK
            default: cp = static_cast<char32_t>(0x1F300 + r.below(0x300)); break;         // emoji (two \u)
        }
        append_utf8(s, cp);
    }
    return s;
}

double random_double(Rng& r) {
    if (r.chance(40)) return static_cast<double>(r.below(2000001) - 1000000);
    if (r.chance(30)) return static_cast<double>(r.below(2000001) - 1000000) / 100.0;
    for (;;) {  // any bit pattern, discarding NaN and infinities
        const std::uint64_t bits = r.next();
        double d;
        std::memcpy(&d, &bits, sizeof d);
        if (std::isfinite(d)) return d;
    }
}

Json random_json(Rng& r, int depth) {
    const int kind = r.below(depth >= 4 ? 4 : 6);
    switch (kind) {
        case 0: return Json{};
        case 1: return Json{r.chance(50)};
        case 2: return Json{random_double(r)};
        case 3: return Json{random_string(r)};
        case 4: {
            Json::Array a;
            for (int i = r.below(5); i > 0; --i) a.push_back(random_json(r, depth + 1));
            return Json{std::move(a)};
        }
        default: {
            Json::Object o;
            for (int i = r.below(5); i > 0; --i) o.emplace_back(random_string(r), random_json(r, depth + 1));
            return Json{std::move(o)};
        }
    }
}

std::string mutate(Rng& r, std::string s) {
    const int kind = r.below(5);
    if (s.empty()) return std::string(1, static_cast<char>(r.below(256)));
    const std::size_t at = static_cast<std::size_t>(r.below(static_cast<int>(s.size())));
    switch (kind) {
        case 0: s[at] = static_cast<char>(r.below(256)); break;                         // change a byte
        case 1: s.erase(at, 1 + static_cast<std::size_t>(r.below(3))); break;           // delete
        case 2: s.insert(at, 1, "{}[],:\"\\0-+.eE \n"[r.below(16)]); break;            // insert a symbol
        case 3: s.resize(at); break;                                                    // cut
        default: s.insert(at, s.substr(at, 1 + static_cast<std::size_t>(r.below(6)))); break;  // duplicate a piece
    }
    return s;
}

std::string read_example(const char* relative) {
    std::ifstream in(std::string(RUDO_ROOT) + "/" + relative, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

}  // namespace

// === JSON ================================================================================

TEST(json_writing_and_reading_gives_the_same_5000_times) {
    Rng r(1);
    int bad = 0;
    for (int i = 0; i < 5000; ++i) {
        const Json original = random_json(r, 0);
        const std::string text = dump(original);
        const auto back = parse(text);
        if (!back || !(*back == original)) {
            if (++bad <= 3) std::printf("    iteration %d: %s\n", i, text.substr(0, 120).c_str());
        }
    }
    CHECK_EQ(bad, 0);
}

TEST(json_dump_is_stable_dump_parse_dump) {
    Rng r(2);
    int bad = 0;
    for (int i = 0; i < 2000; ++i) {
        const std::string a = dump(random_json(r, 0));
        const auto p = parse(a);
        if (!p || dump(*p) != a) ++bad;
    }
    CHECK_EQ(bad, 0);
}

TEST(broken_json_never_crashes_and_always_gives_a_position) {
    Rng r(3);
    int accepted = 0, rejected = 0, no_position = 0;
    for (int i = 0; i < 20000; ++i) {
        std::string text = dump(random_json(r, 0));
        for (int m = 1 + r.below(3); m > 0; --m) text = mutate(r, text);
        const auto p = parse(text);
        if (p) {
            ++accepted;
            // Whatever is accepted must be writable as valid UTF-8 and read back the same. The bytes that were
            // not UTF-8 are replaced the first time, so what is compared is what was written.
            const std::string written = dump(*p);
            const auto again = parse(written);
            if (!again || dump(*again) != written || find_invalid_utf8(written) != std::string::npos) ++no_position;
        } else {
            ++rejected;
            if (p.error().line < 1 || p.error().col < 1) ++no_position;
        }
    }
    CHECK_EQ(no_position, 0);
    CHECK(rejected > 1000);  // the fuzzer does break things
    CHECK(accepted > 0);
}

TEST(json_any_proper_prefix_of_an_object_or_list_is_invalid) {
    Rng r(4);
    int checked = 0, wrongly_accepted = 0;
    for (int i = 0; i < 400; ++i) {
        Json::Array wrapper;
        wrapper.push_back(random_json(r, 1));
        const std::string text = dump(Json{std::move(wrapper)});
        for (std::size_t k = 0; k < text.size(); ++k) {
            ++checked;
            if (parse(text.substr(0, k))) ++wrongly_accepted;
        }
    }
    CHECK(checked > 10000);
    CHECK_EQ(wrongly_accepted, 0);
}

TEST(json_exact_nesting_limit_64_yes_65_no) {
    const auto nested = [](int n, bool arrays) {
        std::string s;
        for (int i = 0; i < n; ++i) s += arrays ? "[" : "{\"a\":";
        s += "1";
        for (int i = 0; i < n; ++i) s += arrays ? "]" : "}";
        return s;
    };
    for (const bool arrays : {true, false}) {
        CHECK(parse(nested(63, arrays)).has_value());
        CHECK(parse(nested(64, arrays)).has_value());
        CHECK(!parse(nested(65, arrays)).has_value());
        CHECK(!parse(nested(1000, arrays)).has_value());
    }
}

TEST(expression_exact_nesting_limit) {
    const auto nested = [](int n) { return std::string(static_cast<std::size_t>(n), '(') + "1" + std::string(static_cast<std::size_t>(n), ')'); };
    CHECK(parse_expr_text(nested(10)).has_value());
    CHECK(!parse_expr_text(nested(500)).has_value());
    CHECK(!parse_expr_text(nested(100000)).has_value());  // without overflowing the stack
}

TEST(json_random_binary_garbage_does_not_crash) {
    Rng r(5);
    for (int i = 0; i < 5000; ++i) {
        std::string junk;
        for (int n = r.below(64); n > 0; --n) junk += static_cast<char>(r.below(256));
        const auto p = parse(junk);
        if (!p) CHECK(p.error().line >= 1);
    }
}

// --- expressions: against a reference computation ---

namespace {

struct Node {
    enum K { Lit, Var, Neg, Bin, Abs } k = Lit;
    double value = 0;          // Lit
    int var = 0;               // Var: 0 a, 1 b, 2 c
    char op = '+';             // Bin
    std::vector<Node> kids;
};

int prec(const Node& n) {
    if (n.k == Node::Bin) return (n.op == '+' || n.op == '-') ? 1 : 2;
    if (n.k == Node::Neg) return 3;
    return 4;
}

Node random_node(Rng& r, int depth) {
    Node n;
    const int kind = depth >= 5 ? r.below(2) : r.below(10);
    if (kind == 0) {
        n.k = Node::Lit;
        n.value = static_cast<double>(r.below(1000)) / (r.chance(50) ? 100.0 : 1.0);
    } else if (kind == 1) {
        n.k = Node::Var;
        n.var = r.below(3);
    } else if (kind == 2) {
        n.k = Node::Neg;
        n.kids.push_back(random_node(r, depth + 1));
    } else if (kind == 3) {
        n.k = Node::Abs;
        n.kids.push_back(random_node(r, depth + 1));
    } else {
        n.k = Node::Bin;
        n.op = "+-*/"[r.below(4)];
        n.kids.push_back(random_node(r, depth + 1));
        n.kids.push_back(random_node(r, depth + 1));
    }
    return n;
}

// Reference computation. `div0` is set if something is divided by zero.
double ref(const Node& n, const double (&vars)[3], bool& div0) {
    switch (n.k) {
        case Node::Lit: return n.value;
        case Node::Var: return vars[n.var];
        case Node::Neg: return -ref(n.kids[0], vars, div0);
        case Node::Abs: return std::abs(ref(n.kids[0], vars, div0));
        case Node::Bin: {
            const double a = ref(n.kids[0], vars, div0), b = ref(n.kids[1], vars, div0);
            switch (n.op) {
                case '+': return a + b;
                case '-': return a - b;
                case '*': return a * b;
                default:
                    if (b == 0) {
                        div0 = true;
                        return 0;
                    }
                    return a / b;
            }
        }
    }
    return 0;
}

std::string literal(double v) {
    char buf[40];
    const auto r = std::to_chars(buf, buf + sizeof buf, v);
    return std::string(buf, r.ptr);
}

// `minimal`: only the necessary parentheses (tests precedence); otherwise, all of them.
std::string print(const Node& n, bool minimal) {
    switch (n.k) {
        case Node::Lit: return literal(n.value);
        case Node::Var: return std::string(1, "abc"[n.var]);
        case Node::Abs: return "abs(" + print(n.kids[0], minimal) + ")";
        case Node::Neg: {
            const bool wrap = !minimal || n.kids[0].k == Node::Bin;
            return "-" + (wrap ? "(" + print(n.kids[0], minimal) + ")" : print(n.kids[0], minimal));
        }
        case Node::Bin: {
            const Node& l = n.kids[0];
            const Node& rr = n.kids[1];
            const bool wl = !minimal || prec(l) < prec(n);
            const bool wr = !minimal || prec(rr) <= prec(n);  // left-associative: 8-(3-1) needs parentheses
            return (wl ? "(" + print(l, minimal) + ")" : print(l, minimal)) + " " + n.op + " " +
                   (wr ? "(" + print(rr, minimal) + ")" : print(rr, minimal));
        }
    }
    return "";
}

}  // namespace

TEST(expressions_the_evaluator_matches_the_reference_10000_times) {
    Rng r(6);
    int compared = 0, mismatches = 0, div_zero_missed = 0;
    for (int i = 0; i < 10000; ++i) {
        const Node tree = random_node(r, 0);
        const double vars[3] = {static_cast<double>(r.below(2000) - 1000) / 10.0, static_cast<double>(r.below(2000) - 1000) / 10.0,
                                static_cast<double>(r.below(5))};
        Json::Object o;
        o.emplace_back("a", Json{vars[0]});
        o.emplace_back("b", Json{vars[1]});
        o.emplace_back("c", Json{vars[2]});
        const Json response{std::move(o)};

        bool div0 = false;
        const double expected = ref(tree, vars, div0);

        for (const bool minimal : {false, true}) {
            const std::string text = print(tree, minimal);
            auto parsed = parse_expr_text(text);
            if (!parsed) {
                ++mismatches;
                std::printf("    could not be read: %s (%s)\n", text.c_str(), parsed.error().msg.c_str());
                continue;
            }
            const auto got = evaluate(**parsed, response);
            if (div0) {
                if (got) ++div_zero_missed;
                continue;
            }
            if (!std::isfinite(expected)) continue;
            ++compared;
            const double* g = got ? std::get_if<double>(&*got) : nullptr;
            if (!g || std::abs(*g - expected) > 1e-9 * std::max(1.0, std::abs(expected))) {
                if (++mismatches <= 3) std::printf("    %s → expected %.17g\n", text.c_str(), expected);
            }
        }
    }
    CHECK(compared > 10000);
    CHECK_EQ(mismatches, 0);
    CHECK_EQ(div_zero_missed, 0);
}

TEST(expressions_formatting_and_reading_back_keeps_the_value) {
    Rng r(7);
    int bad = 0, n = 0;
    for (int i = 0; i < 3000; ++i) {
        const Node tree = random_node(r, 0);
        const double vars[3] = {1.5, -2.25, 3};
        bool div0 = false;
        const double expected = ref(tree, vars, div0);
        if (div0 || !std::isfinite(expected)) continue;
        Json::Object o;
        o.emplace_back("a", Json{vars[0]});
        o.emplace_back("b", Json{vars[1]});
        o.emplace_back("c", Json{vars[2]});
        const Json response{std::move(o)};

        auto first = parse_expr_text(print(tree, true));
        if (!first) { ++bad; continue; }
        const std::string pretty = format_expr(**first);
        auto second = parse_expr_text(pretty);
        if (!second) { ++bad; continue; }
        const auto v = evaluate(**second, response);
        const double* g = v ? std::get_if<double>(&*v) : nullptr;
        ++n;
        if (!g || std::abs(*g - expected) > 1e-9 * std::max(1.0, std::abs(expected))) ++bad;
    }
    CHECK(n > 2000);
    CHECK_EQ(bad, 0);
}

TEST(broken_expressions_never_crash) {
    Rng r(8);
    int errors = 0;
    for (int i = 0; i < 20000; ++i) {
        std::string text = print(random_node(r, 0), r.chance(50));
        for (int m = r.below(4); m > 0; --m) text = mutate(r, text);
        const auto p = parse_expr_text(text);
        if (!p) {
            ++errors;
            CHECK(p.error().line >= 1 || p.error().msg.size() > 0);
        }
    }
    CHECK(errors > 3000);
}

// --- the .flow loader ---

TEST(a_randomly_mangled_flow_never_crashes_and_is_consistent) {
    const std::string base = read_example("tests/fixtures/invoices.flow");
    CHECK(!base.empty());
    const std::string other = read_example("tests/fixtures/classify.flow");
    Rng r(9);
    int incoherent = 0, valid = 0, invalid = 0;
    for (int i = 0; i < 6000; ++i) {
        std::string text = r.chance(30) ? other : base;
        for (int m = 1 + r.below(4); m > 0; --m) text = mutate(r, text);
        const LoadedStep l = load_step(text);
        const bool has_error = std::any_of(l.diagnostics.begin(), l.diagnostics.end(), [](const Diagnostic& d) { return !d.warning; });
        // Valid ⇔ there is a flow ⇔ no errors. And every error has a message.
        if (l.ok() == has_error) ++incoherent;
        for (const Diagnostic& d : l.diagnostics) {
            if (d.msg.empty() || d.line < 0 || d.col < 0) ++incoherent;
        }
        (l.ok() ? valid : invalid)++;
    }
    CHECK_EQ(incoherent, 0);
    CHECK(invalid > 1000);
    CHECK(valid > 100);  // not every mutant breaks: the fuzzer also produces valid flows
}

// --- resuming: cutting the output at any byte ---

namespace {

OneStep facturas_flow() {
    const LoadedStep l = load_step(read_example("tests/fixtures/invoices.flow"));
    if (!l.ok()) {
        std::printf("    tests/fixtures/invoices.flow does not load\n");
        ++minitest::failures_in_current();
        return {};
    }
    return *l.flow;
}

const std::string kGoodReply = R"({"supplier":"Sol","base":100,"vat":21,"total":121})";

}  // namespace

TEST(resuming_after_cutting_the_output_at_any_byte_neither_loses_nor_invents) {
    const OneStep flow = facturas_flow();
    const std::string flow_text = read_example("tests/fixtures/invoices.flow");
    std::vector<Input> docs;
    for (int i = 0; i < 6; ++i) docs.push_back({"d" + std::to_string(i) + ".txt", "document " + std::to_string(i)});

    std::vector<Result<Reply>> replies(6, FakeEngine::say(kGoodReply));
    FakeEngine fake(replies);
    VectorSink full;
    batch(flow, docs, fake, {}, full);
    CHECK_EQ(full.lines.size(), std::size_t{6});
    std::string whole;
    for (const std::string& l : full.lines) whole += l + "\n";

    int bad = 0;
    for (std::size_t cut = 0; cut <= whole.size(); ++cut) {
        const std::string prefix = whole.substr(0, cut);
        const DoneMap done = read_done(prefix);
        // There must be exactly as many records as COMPLETE lines fit in the prefix.
        std::size_t complete = 0;
        for (std::size_t i = 0, end = 0; i < full.lines.size(); ++i) {
            end += full.lines[i].size() + 1;
            if (end <= cut) ++complete;
        }
        if (done.size() != complete) ++bad;
        // And resuming from there processes exactly what is missing, each document once.
        FakeEngine resume(std::vector<Result<Reply>>(6, FakeEngine::say(kGoodReply)));
        VectorSink rest;
        const BatchSummary s = batch(flow, docs, resume, done, rest);
        if (s.skipped != static_cast<int>(complete) || s.processed() != 6 - static_cast<int>(complete) ||
            resume.seen.size() != 6 - complete) {
            ++bad;
        }
    }
    CHECK_EQ(bad, 0);
}

TEST(output_edited_on_windows_with_crlf_reads_the_same) {
    const OneStep flow = facturas_flow();
    const std::string flow_text = read_example("tests/fixtures/invoices.flow");
    std::vector<Input> docs = {{"a", "one"}, {"b", "two"}, {"c", "three"}};
    FakeEngine fake(std::vector<Result<Reply>>(3, FakeEngine::say(kGoodReply)));
    VectorSink out;
    batch(flow, docs, fake, {}, out);
    std::string lf, crlf;
    for (const std::string& l : out.lines) {
        lf += l + "\n";
        crlf += l + "\r\n";
    }
    const DoneMap a = read_done(lf), b = read_done(crlf);
    CHECK_EQ(a.size(), std::size_t{3});
    CHECK_EQ(b.size(), std::size_t{3});
    for (const auto& [id, entry] : a) {
        CHECK(b.count(id) == 1);
        if (b.count(id)) CHECK_EQ(b.at(id).fingerprint, entry.fingerprint);
    }
}

TEST(stopping_at_any_document_and_resuming_processes_each_one_exactly_once) {
    const OneStep flow = facturas_flow();
    const std::string flow_text = read_example("tests/fixtures/invoices.flow");
    std::vector<Input> docs;
    for (int i = 0; i < 8; ++i) docs.push_back({"d" + std::to_string(i), "doc " + std::to_string(i)});

    int bad = 0;
    for (int stop_after = 0; stop_after <= 8; ++stop_after) {
        VectorSink out;
        FakeEngine first(std::vector<Result<Reply>>(8, FakeEngine::say(kGoodReply)));
        int polled = 0;
        batch(flow, docs, first, {}, out, {}, [&] { return polled++ >= stop_after; });

        std::string text;
        for (const std::string& l : out.lines) text += l + "\n";
        FakeEngine second(std::vector<Result<Reply>>(8, FakeEngine::say(kGoodReply)));
        VectorSink out2;
        batch(flow, docs, second, read_done(text), out2);

        if (first.seen.size() + second.seen.size() != 8) ++bad;                  // no more and no less
        if (out.lines.size() + out2.lines.size() != 8) ++bad;
        for (const std::string& l : out2.lines) {                                // and without repeating any
            const auto j = parse(l);
            const std::string* id = j ? as_string(get(*j, "id")) : nullptr;
            if (!id) { ++bad; continue; }
            for (const std::string& l1 : out.lines) {
                const auto j1 = parse(l1);
                if (j1 && as_string(get(*j1, "id")) && *as_string(get(*j1, "id")) == *id) ++bad;
            }
        }
    }
    CHECK_EQ(bad, 0);
}

// --- fingerprint ---

TEST(the_fingerprint_changes_with_any_ingredient_and_does_not_mix_up_boundaries) {
    const std::string base = fingerprint("flow", "model", "input");
    CHECK_EQ(base.size(), std::size_t{16});
    CHECK(base == fingerprint("flow", "model", "input"));
    CHECK(base != fingerprint("flow2", "model", "input"));
    CHECK(base != fingerprint("flow", "model2", "input"));
    CHECK(base != fingerprint("flow", "model", "input2"));
    // Moving a letter from one field to the next must not give the same fingerprint.
    CHECK(fingerprint("ab", "c", "") != fingerprint("a", "bc", ""));
    CHECK(fingerprint("", "ab", "c") != fingerprint("", "a", "bc"));
    // No collisions among 5000 different inputs.
    std::vector<std::string> seen;
    for (int i = 0; i < 5000; ++i) seen.push_back(fingerprint("f", "m", "doc " + std::to_string(i)));
    std::sort(seen.begin(), seen.end());
    CHECK(std::adjacent_find(seen.begin(), seen.end()) == seen.end());
}

// --- engine: any sequence of model responses ---

namespace {

enum class Kind { Good, BadCheck, NotJson, Truncated, WrongType, ExtraField, MissingField, Empty };

std::string reply_text(Kind k) {
    switch (k) {
        case Kind::Good: return kGoodReply;
        case Kind::BadCheck: return R"({"supplier":"Sol","base":100,"vat":21,"total":212})";
        case Kind::NotJson: return "Sure, here is the data: supplier Sol";
        case Kind::Truncated: return R"({"supplier":"Sol","base":1)";
        case Kind::WrongType: return R"({"supplier":"Sol","base":"hundred","vat":21,"total":121})";
        case Kind::ExtraField: return R"({"supplier":"Sol","base":100,"vat":21,"total":121,"extra":1})";
        case Kind::MissingField: return R"({"supplier":"Sol","base":100,"vat":21})";
        case Kind::Empty: return "";
    }
    return "";
}

}  // namespace

TEST(engine_with_random_sequences_of_responses_the_verdict_always_adds_up) {
    Rng r(10);
    int bad = 0, accepted = 0, rejected = 0;
    for (int i = 0; i < 3000; ++i) {
        const int retry = r.below(4);
        const std::string src = "flow f\nstep s\n  model = \"m\"\n  prompt = \"{input}\"\n"
                                "  output = { supplier: string, base: number, vat: number, total: number }\n"
                                "  check = abs(base + vat - total) < 0.01\n  retry = " + std::to_string(retry) + "\n";
        const LoadedStep l = load_step(src);
        if (!l.ok()) { ++bad; continue; }

        std::vector<Kind> kinds;
        std::vector<Result<Reply>> replies;
        for (int k = 0; k <= retry; ++k) {
            const Kind kind = static_cast<Kind>(r.below(8));
            kinds.push_back(kind);
            replies.push_back(kind == Kind::Truncated ? FakeEngine::say(reply_text(kind), "length") : FakeEngine::say(reply_text(kind)));
        }
        FakeEngine fake(replies);
        const auto result = process(l.flow->step, fake, "document");
        if (!result) { ++bad; continue; }

        // Expected verdict: accepted on the first good attempt, or rejected after using them all up.
        int first_good = -1;
        for (int k = 0; k <= retry; ++k) {
            if (kinds[static_cast<std::size_t>(k)] == Kind::Good) { first_good = k; break; }
        }
        if (first_good >= 0) {
            ++accepted;
            if (!result->accepted || result->attempts != first_good + 1 || !result->reason.empty()) ++bad;
        } else {
            ++rejected;
            if (result->accepted || result->attempts != retry + 1 || result->reason.empty()) ++bad;
        }
        if (static_cast<int>(fake.seen.size()) != result->attempts) ++bad;   // one call per attempt
        if (result->attempts > 1 + retry) ++bad;                              // never more than 1 + retry
        // Every retry carries the reason of the previous failure.
        for (std::size_t k = 1; k < fake.seen.size(); ++k) {
            if (fake.seen[k].prompt.find("Fix the error") == std::string::npos) ++bad;
        }
    }
    CHECK_EQ(bad, 0);
    CHECK(accepted > 300 && rejected > 300);
}

// --- measuring: totals and properties of the interval ---

TEST(wilson_properties_for_every_n_up_to_200) {
    int bad = 0;
    for (int n = 1; n <= 200; ++n) {
        double prev_low = -1, prev_high = -1;
        for (int s = 0; s <= n; ++s) {
            const Interval iv = wilson(s, n);
            const double p = static_cast<double>(s) / n;
            if (!(iv.low >= 0 && iv.high <= 1 && iv.low <= p + 1e-12 && p <= iv.high + 1e-12 && iv.low <= iv.high)) ++bad;
            if (iv.low < prev_low - 1e-12 || iv.high < prev_high - 1e-12) ++bad;  // grows with the hits
            prev_low = iv.low;
            prev_high = iv.high;
        }
    }
    CHECK_EQ(bad, 0);
    // More cases with the same proportion give a narrower interval.
    const Interval small = wilson(9, 10), large = wilson(90, 100);
    CHECK((large.high - large.low) < (small.high - small.low));
}

TEST(measuring_the_three_results_always_add_up_to_the_total) {
    Rng r(11);
    int bad = 0;
    const OneStep flow = facturas_flow();
    for (int i = 0; i < 200; ++i) {
        const int n = 1 + r.below(8);
        std::vector<TestCase> cases;
        std::vector<Result<Reply>> replies;
        for (int k = 0; k < n; ++k) {
            cases.push_back({"c" + std::to_string(k), "doc",
                             Json::Object{{"supplier", "Sol"}, {"total", 121.0}}});
            switch (r.below(4)) {
                case 0: replies.push_back(FakeEngine::say(kGoodReply)); break;                                         // correct
                case 1: replies.push_back(FakeEngine::say(reply_text(Kind::BadCheck))); break;                       // rejected (retry=2: asks for 3)
                case 2: replies.push_back(FakeEngine::say(R"({"supplier":"SOL","base":100,"vat":21,"total":121})")); break;  // wrong
                default: replies.push_back(FakeEngine::say(reply_text(Kind::NotJson))); break;
            }
        }
        // retry = 2: a rejected document spends 3 responses (the same one repeated); one that is
        // accepted on the first try, only one. The queue is built response by response.
        std::vector<Result<Reply>> queue;
        for (const auto& rep : replies) {
            const std::string& c = rep->content;
            const bool accepted_first = c == kGoodReply || c.find("SOL") != std::string::npos;
            queue.push_back(rep);
            if (!accepted_first) { queue.push_back(rep); queue.push_back(rep); }
        }
        FakeEngine fake2(queue);
        const Evaluation ev = measure(flow, cases, fake2);
        if (ev.correct + ev.rejected + ev.wrong != ev.measured() || ev.measured() != n) ++bad;
        if (ev.correct_first > ev.correct) ++bad;
        if (ev.accuracy() < 0 || ev.accuracy() > 1) ++bad;
    }
    CHECK_EQ(bad, 0);
}

// --- programs with several steps: random graphs ---

namespace {

struct RandClient : Engine {
    Rng& r;
    int calls = 0;
    std::vector<std::string> prompts;
    explicit RandClient(Rng& rng) : r(rng) {}
    std::string_view kind() const override { return "fake"; }
    Result<Reply> generate(const Request& req) override {
        ++calls;
        prompts.push_back(req.prompt);
        Reply c;
        if (r.chance(10)) {
            c.content = "not json";
        } else {
            c.content = "{\"n\":" + std::to_string(r.below(101)) + ",\"t\":\"" + (r.chance(50) ? "x" : "y") + "\",\"b\":" + (r.chance(50) ? "true" : "false") + "}";
        }
        return c;
    }
};

std::string target_text(Rng& r, int from, int steps, bool allow_backward) {
    const int k = r.below(20);
    if (k < 2) return "end";
    if (k < 3) return "reject \"random\"";
    int to = k < 14 ? from + 1 : from + 1 + r.below(std::max(1, steps - from));
    if (allow_backward && r.chance(15)) to = r.below(std::max(1, from + 1));
    if (to >= steps) return "end";
    return "s" + std::to_string(to);
}

std::string random_program(Rng& r, bool allow_backward) {
    const int steps = 1 + r.below(8);
    std::string t = "flow g\n";
    for (int i = 0; i < steps; ++i) {
        t += "step s" + std::to_string(i) + "\n  model = \"m\"\n";
        t += "  prompt = \"P" + std::to_string(i) + " {input}";
        for (int k = i > 0 ? r.below(3) : 0; k > 0; --k) {
            const int j = r.chance(97) ? r.below(i) : i + r.below(2);  // almost always an earlier one; sometimes the same or a later one: invalid
            t += " {s" + std::to_string(j) + (r.chance(97) ? ".n" : ".zz") + "}";
        }
        t += "\"\n  output = { n: number, t: enum(\"x\", \"y\"), b: bool }\n";
        if (r.chance(40)) t += "  check = n > " + std::to_string(r.below(30)) + "\n";
        if (r.chance(30)) t += "  retry = " + std::to_string(r.below(3)) + "\n";
        if (r.chance(15)) t += "  fallback_model = \"g\"\n";
        if (r.chance(25)) t += "  on_reject = " + target_text(r, i, steps, allow_backward) + "\n";
        switch (r.below(12)) {
            case 0: t += "  next = " + target_text(r, i, steps, allow_backward) + "\n"; break;
            case 1:
                t += "  next = match t { \"x\" -> " + target_text(r, i, steps, allow_backward) + ", \"y\" -> " + target_text(r, i, steps, allow_backward) + " }\n";
                break;
            case 2:
                t += "  next = when n > " + std::to_string(r.below(100)) + " -> " + target_text(r, i, steps, allow_backward) + " else -> " +
                     target_text(r, i, steps, allow_backward) + "\n";
                break;
            case 3: t += "  next = match b { true -> " + target_text(r, i, steps, allow_backward) + ", else -> end }\n"; break;
            case 4:
                t += "  next = match t { \"x\" -> " + target_text(r, i, steps, allow_backward) + ", else -> s" + std::to_string(std::min(i + 1, steps)) + " }\n";
                break;
            default: break;  // without `next`: the following step
        }
    }
    return t;
}

void collect_targets(const Step& s, std::vector<const Target*>& out) {
    if (s.on_reject) out.push_back(&*s.on_reject);
    if (s.route.kind == Route::Kind::Goto) out.push_back(&s.route.target);
    for (const auto& a : s.route.arms) out.push_back(&a.target);
    for (const auto& a : s.route.whens) out.push_back(&a.target);
    if (s.route.otherwise) out.push_back(&*s.route.otherwise);
}

}  // namespace

TEST(random_programs_what_validates_always_ends_within_budget_and_resolves_its_references) {
    Rng r(2024);
    int valid = 0, invalid = 0, rejected_docs = 0, accepted_docs = 0, multi = 0;
    for (int i = 0; i < 1500; ++i) {
        const std::string text = random_program(r, true);
        const LoadedProgram l = load_program(text);
        const bool has_error = std::any_of(l.diagnostics.begin(), l.diagnostics.end(), [](const Diagnostic& d) { return !d.warning; });
        if (l.ok() == has_error) {
            std::printf("    inconsistent:\n%s\n", text.c_str());
            CHECK(false);
            return;
        }
        if (!l.ok()) {
            ++invalid;
            continue;
        }
        ++valid;
        const Program& p = *l.program;
        multi += p.steps.size() > 1;

        // 1. Every route that validates goes forward.
        for (std::size_t k = 0; k < p.steps.size(); ++k) {
            std::vector<const Target*> ts;
            collect_targets(p.steps[k], ts);
            for (const Target* t : ts) {
                if (t->kind == Target::Kind::Step && p.index_of(t->name) <= static_cast<int>(k)) {
                    std::printf("    backward route accepted:\n%s\n", text.c_str());
                    CHECK(false);
                    return;
                }
            }
        }

        // 2. Running it with random responses: it terminates, respects the budget and leaves no unresolved placeholder.
        for (int doc = 0; doc < 4; ++doc) {
            RandClient c(r);
            VectorSink sink;
            const BatchSummary sum = batch(p, {{"d" + std::to_string(doc), "text"}}, c, {}, {}, sink);
            if (sum.error || sink.lines.empty() || c.calls > p.worst_llm_calls) {
                std::printf("    calls %d > worst case %d, or error:\n%s\n", c.calls, p.worst_llm_calls, text.c_str());
                CHECK(false);
                return;
            }
            for (const std::string& pr : c.prompts) {
                if (pr.find("(missing") != std::string::npos) {
                    std::printf("    reference unresolved at run time:\n%s\n--- prompt ---\n%s\n", text.c_str(), pr.c_str());
                    CHECK(false);
                    return;
                }
            }
            const auto rec = parse(sink.lines.back());
            const std::string* state = rec ? as_string(get(*rec, "status")) : nullptr;
            if (!state) {
                CHECK(false);
                return;
            }
            (*state == "accepted" ? accepted_docs : rejected_docs)++;
        }
    }
    std::printf("    (programs: %d valid, %d invalid, %d with several steps; documents: %d accepted, %d rejected)\n", valid, invalid, multi,
                accepted_docs, rejected_docs);
    CHECK(valid > 250);
    CHECK(invalid > 250);
    CHECK(multi > 100);
    CHECK(accepted_docs > 200);
    CHECK(rejected_docs > 200);
}

TEST(mangled_programs_with_several_steps_never_crash_and_are_consistent) {
    Rng r(77);
    int valid = 0;
    for (int i = 0; i < 4000; ++i) {
        std::string text = random_program(r, false);
        for (int m = r.below(4); m > 0; --m) text = mutate(r, text);
        const LoadedProgram l = load_program(text);
        const bool has_error = std::any_of(l.diagnostics.begin(), l.diagnostics.end(), [](const Diagnostic& d) { return !d.warning; });
        if (l.ok() == has_error) {
            CHECK(false);
            return;
        }
        for (const Diagnostic& d : l.diagnostics) {
            if (d.msg.empty() || d.line < 0 || d.col < 0) CHECK(false);
        }
        valid += l.ok();
    }
    CHECK(valid > 200);
}

TEST(resuming_a_program_after_cutting_the_output_at_any_line_gives_the_same_result) {
    const std::string text = R"(flow f
step a
  model = "m"
  prompt = "A {input}"
  output = { n: number, t: enum("x", "y"), b: bool }
step b
  model = "m"
  prompt = "B {a.n}"
  output = { n: number, t: enum("x", "y"), b: bool }
step c
  model = "m"
  prompt = "C {b.n}"
  output = { n: number, t: enum("x", "y"), b: bool }
)";
    const LoadedProgram l = load_program(text);
    CHECK(l.ok());
    const std::vector<Input> docs = {{"d1", "one"}, {"d2", "two"}, {"d3", "three"}};
    // A deterministic model: the response depends on the prompt.
    struct Det : Engine {
        int calls = 0;
        std::string_view kind() const override { return "fake"; }
        Result<Reply> generate(const Request& q) override {
            ++calls;
            Reply c;
            c.content = "{\"n\":" + std::to_string(q.prompt.size()) + ",\"t\":\"x\",\"b\":true}";
            return c;
        }
    };
    Det full_client;
    VectorSink full;
    batch(*l.program, docs, full_client, {}, {}, full);
    CHECK_EQ(full.lines.size(), std::size_t{12});  // (3 steps + 1 document) × 3

    for (std::size_t cut = 0; cut <= full.lines.size(); ++cut) {
        std::string partial;
        for (std::size_t k = 0; k < cut; ++k) partial += full.lines[k] + "\n";
        Det c;
        VectorSink rest;
        batch(*l.program, docs, c, read_done(partial), read_steps(partial), rest);
        // What is recovered + what is redone = the same as a complete run, and no finished call is repeated.
        VectorSink merged;
        merged.lines.assign(full.lines.begin(), full.lines.begin() + static_cast<std::ptrdiff_t>(cut));
        merged.lines.insert(merged.lines.end(), rest.lines.begin(), rest.lines.end());
        const auto final_of = [](const std::vector<std::string>& lines) {
            std::map<std::string, std::string> m;
            for (const auto& ln : lines) {
                auto j = parse(ln);
                if (j && get(*j, "id")) m[*as_string(get(*j, "id"))] = dump(*get(*j, "response"));
            }
            return m;
        };
        CHECK(final_of(merged.lines) == final_of(full.lines));
        const int expected_calls = 9 - static_cast<int>(std::count_if(full.lines.begin(), full.lines.begin() + static_cast<std::ptrdiff_t>(cut),
                                                                       [](const std::string& ln) { return ln.find("\"doc\":") != std::string::npos; }));
        CHECK(c.calls <= std::max(0, expected_calls));
    }
}

int main() { return minitest::run_all(); }
