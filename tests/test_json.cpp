// Tests of the JSON reader and writer.
#include <cmath>
#include <string>

#include "core/json.hpp"
#include "core/text.hpp"
#include "minitest.hpp"

using namespace rudo;

namespace {

// Shortcuts to build values in the tests.
Json null_() { return Json{nullptr}; }
Json boolean(bool b) { return Json{b}; }
Json num(double d) { return Json{d}; }
Json str(std::string s) { return Json{std::move(s)}; }
Json arr(Json::Array a) { return Json{std::move(a)}; }
Json obj(Json::Object o) { return Json{std::move(o)}; }

// Reads and requires success. On failure it returns null so as not to abort the test.
Json ok(std::string_view text) {
    auto r = parse(text);
    if (!r) {
        std::printf("    parse failed at %d:%d: %s\n    input: %.60s\n", r.error().line,
                    r.error().col, r.error().msg.c_str(), std::string(text).c_str());
        ++minitest::failures_in_current();
        return null_();
    }
    return *r;
}

bool rejects(std::string_view text) { return !parse(text).has_value(); }

}  // namespace

// --- reading: simple values ---

TEST(reads_literals) {
    CHECK_EQ(ok("null"), null_());
    CHECK_EQ(ok("true"), boolean(true));
    CHECK_EQ(ok("false"), boolean(false));
}

TEST(reads_numbers) {
    CHECK_EQ(ok("0"), num(0));
    CHECK_EQ(ok("-12"), num(-12));
    CHECK_EQ(ok("3.5"), num(3.5));
    CHECK_EQ(ok("1e3"), num(1000));
    CHECK_EQ(ok("-2.5E-2"), num(-0.025));
}

TEST(rejects_malformed_numbers) {
    CHECK(rejects("01"));
    CHECK(rejects("+1"));
    CHECK(rejects("1."));
    CHECK(rejects(".5"));
    CHECK(rejects("-"));
    CHECK(rejects("1e"));
    CHECK(rejects("NaN"));
    CHECK(rejects("Infinity"));
    CHECK(rejects("-Infinity"));
}

TEST(reads_strings) {
    CHECK_EQ(ok(R"("")"), str(""));
    CHECK_EQ(ok(R"("hello")"), str("hello"));
    CHECK_EQ(ok(R"("a\nb\t\"c\"\\")"), str("a\nb\t\"c\"\\"));
    CHECK_EQ(ok(R"("a\/b")"), str("a/b"));
}

TEST(reads_escaped_unicode) {
    CHECK_EQ(ok(R"("á")"), str("\xC3\xA1"));              // á
    CHECK_EQ(ok(R"("€")"), str("\xE2\x82\xAC"));          // €
    // Emoji = surrogate pair: U+1F600 😀
    CHECK_EQ(ok(R"("😀")"), str("\xF0\x9F\x98\x80"));
}

TEST(rejects_malformed_unicode) {
    CHECK(rejects(R"("\ud83d")"));         // high surrogate without its pair
    CHECK(rejects(R"("\ude00")"));         // lone low surrogate
    CHECK(rejects(R"("\ud83dx")"));
    CHECK(rejects(R"("\u12")"));           // missing digits
    CHECK(rejects(R"("\uZZZZ")"));
}

TEST(rejects_malformed_strings) {
    CHECK(rejects(R"("unclosed)"));
    CHECK(rejects("\"line\nbreak\""));  // unescaped control character
    CHECK(rejects(R"("\q")"));              // invalid escape
}

// --- reading: structures ---

TEST(reads_arrays) {
    CHECK_EQ(ok("[]"), arr({}));
    CHECK_EQ(ok("[1, 2 ,3]"), arr({num(1), num(2), num(3)}));
    CHECK_EQ(ok("[[], [null]]"), arr({arr({}), arr({null_()})}));
}

TEST(reads_objects_and_keeps_the_order) {
    CHECK_EQ(ok("{}"), obj({}));
    CHECK_EQ(ok(R"({"b":1,"a":2})"), obj({{"b", num(1)}, {"a", num(2)}}));
    CHECK(!(ok(R"({"b":1,"a":2})") == ok(R"({"a":2,"b":1})")));  // order matters
}

TEST(accepts_whitespace) {
    CHECK_EQ(ok(" \t\r\n [ 1 ,\n 2 ] \n"), arr({num(1), num(2)}));
}

TEST(rejects_trailing_commas) {
    CHECK(rejects("[1,]"));
    CHECK(rejects(R"({"a":1,})"));
    CHECK(rejects("[,1]"));
    CHECK(rejects("[1 2]"));
}

TEST(rejects_trailing_text) {
    CHECK(rejects("1 2"));
    CHECK(rejects("{} x"));
    CHECK(rejects("[]]"));
    CHECK(rejects(""));
    CHECK(rejects("   "));
}

TEST(limits_the_depth) {
    auto nested = [](int n) { return std::string(n, '[') + std::string(n, ']'); };
    CHECK(parse(nested(kMaxDepth)).has_value());
    CHECK(rejects(nested(kMaxDepth + 1)));
    CHECK(rejects(nested(100000)));  // must not overflow the stack
}

// --- errors with position ---

TEST(an_error_gives_line_and_column) {
    auto r = parse("{\n  \"a\": 1,\n  \"b\": ?\n}");
    CHECK(!r.has_value());
    if (!r) {
        CHECK_EQ(r.error().line, 3);
        CHECK_EQ(r.error().col, 8);
    }
}

TEST(an_error_on_the_first_line) {
    auto r = parse("[1, x]");
    CHECK(!r.has_value());
    if (!r) {
        CHECK_EQ(r.error().line, 1);
        CHECK_EQ(r.error().col, 5);
    }
}

// --- writing and round trip ---

TEST(writes_simple_values) {
    CHECK_EQ(dump(null_()), std::string("null"));
    CHECK_EQ(dump(boolean(true)), std::string("true"));
    CHECK_EQ(dump(num(42)), std::string("42"));
    CHECK_EQ(dump(str("a\"b\n")), std::string(R"("a\"b\n")"));
    CHECK_EQ(dump(arr({num(1), num(2)})), std::string("[1,2]"));
    CHECK_EQ(dump(obj({{"k", boolean(false)}})), std::string(R"({"k":false})"));
}

TEST(escapes_control_characters) {
    CHECK_EQ(dump(str(std::string("\x01", 1))), std::string(R"("\u0001")"));
}

TEST(round_trip) {
    // push_back instead of a braced array: avoids a false positive of
    // -Wmaybe-uninitialized in GCC 13 with variant + string at -O2.
    std::vector<Json> values;
    values.push_back(null_());
    values.push_back(boolean(false));
    values.push_back(num(0.1));
    values.push_back(num(1e300));
    values.push_back(num(-1234.5678));
    values.push_back(num(1.0 / 3.0));  // requires enough digits: uses std::to_chars
    values.push_back(str("áéí €  😀 \n\t\"\\"));
    values.push_back(arr({num(1), str("x"), arr({}), obj({})}));
    values.push_back(obj({{"z", num(1)}, {"a", arr({null_(), boolean(true)})}}));
    for (const Json& j : values) {
        auto r = parse(dump(j));
        CHECK(r.has_value());
        if (r) CHECK_EQ(*r, j);
    }
}

// --- design decisions ---

TEST(rejects_numbers_out_of_range) {
    CHECK(rejects("1e999"));
    CHECK(rejects("-1e999"));
}

TEST(keeps_repeated_keys) {
    CHECK_EQ(ok(R"({"a":1,"a":2})"), obj({{"a", num(1)}, {"a", num(2)}}));
}

TEST(nan_and_infinity_are_written_as_null) {
    CHECK_EQ(dump(num(std::nan(""))), std::string("null"));
    CHECK_EQ(dump(num(HUGE_VAL)), std::string("null"));
}

TEST(raw_utf8_passes_untouched) {
    CHECK_EQ(ok("\"\xC3\xA1 \xF0\x9F\x98\x80\""), str("\xC3\xA1 \xF0\x9F\x98\x80"));
    CHECK_EQ(dump(str("\xC3\xA1")), std::string("\"\xC3\xA1\""));
}

TEST(numbers_read_the_same_in_any_locale) {
    // from_chars ignores the locale: "3.5" is always 3.5.
    CHECK_EQ(ok("[3.5, 0.1]"), arr({num(3.5), num(0.1)}));
}

TEST(what_is_not_utf8_is_written_as_a_replacement_character) {
    CHECK_EQ(dump(str("caf\xE9!")), std::string("\"caf\xEF\xBF\xBD!\""));       // Windows-1252
    CHECK_EQ(dump(str("\xC3")), std::string("\"\xEF\xBF\xBD\""));                // cut in the middle
    CHECK_EQ(dump(obj({{"\xFF", num(1)}})), std::string("{\"\xEF\xBF\xBD\":1}"));  // also in a key
}

TEST(valid_utf8_is_told_apart) {
    const auto valid = [](std::string_view s) { return find_invalid_utf8(s) == std::string_view::npos; };
    CHECK(valid("") && valid("a\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80") && valid("\xED\x9F\xBF\xEE\x80\x80\xF4\x8F\xBF\xBF"));
    CHECK_EQ(find_invalid_utf8("ab\xE9" "cd"), std::size_t{2});
    CHECK(!valid("\xC0\xAF") && !valid("\xE0\x80\xAF") && !valid("\xF0\x80\x80\x80"));  // longer than needed
    CHECK(!valid("\xED\xA0\x80") && !valid("\xF4\x90\x80\x80") && !valid("\xF5\x80\x80\x80") && !valid("\x80"));
    CHECK(!valid("\xE2\x82") && !valid("\xF0\x9F\x98"));
}

TEST(a_text_is_not_cut_in_the_middle_of_a_character) {
    CHECK_EQ(clip("a\xC3\xA9z", 2), std::string("a…"));
    CHECK_EQ(clip("a\xC3\xA9z", 3), std::string("a\xC3\xA9…"));
    CHECK_EQ(clip("ab \n", 10), std::string("ab"));
}

int main() { return minitest::run_all(); }
