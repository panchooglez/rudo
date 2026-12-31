#include "core/json.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <system_error>

#include "core/text.hpp"

namespace rudo {
namespace {

// Only used inside the reader to unwind the recursion; parse() catches it
// and returns a Result, so it never crosses the public API.
struct ParseFailure {
    Error error;
};

class Parser {
public:
    explicit Parser(std::string_view text) : s_(text) {}

    Json document() {
        skip_ws();
        Json v = value(0);
        skip_ws();
        if (i_ < s_.size()) fail("unexpected text after the value");
        return v;
    }

private:
    std::string_view s_;
    std::size_t i_ = 0;

    // --- errors ---

    [[noreturn]] void fail_at(std::size_t pos, std::string msg) const {
        int line = 1;
        std::size_t line_start = 0;
        for (std::size_t k = 0; k < pos && k < s_.size(); ++k) {
            if (s_[k] == '\n') {
                ++line;
                line_start = k + 1;
            }
        }
        throw ParseFailure{Error{std::move(msg), line, static_cast<int>(pos - line_start) + 1}};
    }
    [[noreturn]] void fail(std::string msg) const { fail_at(i_, std::move(msg)); }

    [[noreturn]] void unexpected(const char* wanted) const {
        if (i_ >= s_.size()) fail(std::string("unexpected end of input, expected ") + wanted);
        const auto c = static_cast<unsigned char>(s_[i_]);
        std::string shown;
        if (c >= 0x20 && c < 0x7f) {
            shown = std::string("'") + static_cast<char>(c) + "'";
        } else {
            static constexpr char hex[] = "0123456789abcdef";
            shown = std::string("byte 0x") + hex[c >> 4] + hex[c & 15];
        }
        fail(std::string("expected ") + wanted + ", found " + shown);
    }

    // --- helpers ---

    bool at_end() const { return i_ >= s_.size(); }
    char peek() const { return at_end() ? '\0' : s_[i_]; }
    static bool is_digit(char c) { return c >= '0' && c <= '9'; }

    void skip_ws() {
        while (!at_end() && (s_[i_] == ' ' || s_[i_] == '\t' || s_[i_] == '\n' || s_[i_] == '\r')) ++i_;
    }

    // --- values ---

    // `depth` = array/object levels around this value.
    Json value(int depth) {
        if (at_end()) unexpected("a value");
        switch (s_[i_]) {
            case '{': return object(depth + 1);
            case '[': return array(depth + 1);
            case '"': return string();
            case 't': literal("true"); return true;
            case 'f': literal("false"); return false;
            case 'n': literal("null"); return nullptr;
            default:
                if (s_[i_] == '-' || is_digit(s_[i_])) return number();
                unexpected("a value");
        }
    }

    void literal(std::string_view word) {
        if (s_.substr(i_, word.size()) != word) unexpected(("'" + std::string(word) + "'").c_str());
        i_ += word.size();
    }

    Json array(int depth) {
        if (depth > kMaxDepth) fail("nesting deeper than " + std::to_string(kMaxDepth) + " levels");
        ++i_;  // [
        Json::Array items;
        skip_ws();
        if (peek() == ']' && !at_end()) {
            ++i_;
            return items;
        }
        for (;;) {
            skip_ws();
            items.push_back(value(depth));
            skip_ws();
            if (!at_end() && s_[i_] == ',') {
                ++i_;
            } else if (!at_end() && s_[i_] == ']') {
                ++i_;
                return items;
            } else {
                unexpected("',' or ']'");
            }
        }
    }

    Json object(int depth) {
        if (depth > kMaxDepth) fail("nesting deeper than " + std::to_string(kMaxDepth) + " levels");
        ++i_;  // {
        Json::Object members;
        skip_ws();
        if (!at_end() && s_[i_] == '}') {
            ++i_;
            return members;
        }
        for (;;) {
            skip_ws();
            if (at_end() || s_[i_] != '"') unexpected("a quoted key");
            std::string key = string();
            skip_ws();
            if (at_end() || s_[i_] != ':') unexpected("':'");
            ++i_;
            skip_ws();
            members.emplace_back(std::move(key), value(depth));
            skip_ws();
            if (!at_end() && s_[i_] == ',') {
                ++i_;
            } else if (!at_end() && s_[i_] == '}') {
                ++i_;
                return members;
            } else {
                unexpected("',' or '}'");
            }
        }
    }

    // --- numbers ---

    double number() {
        const std::size_t start = i_;
        if (peek() == '-') ++i_;
        if (at_end() || !is_digit(s_[i_])) unexpected("a digit");
        if (s_[i_] == '0') {
            ++i_;
            if (!at_end() && is_digit(s_[i_])) fail("numbers cannot start with 0");
        } else {
            while (!at_end() && is_digit(s_[i_])) ++i_;
        }
        if (!at_end() && s_[i_] == '.') {
            ++i_;
            if (at_end() || !is_digit(s_[i_])) unexpected("a digit after the decimal point");
            while (!at_end() && is_digit(s_[i_])) ++i_;
        }
        if (!at_end() && (s_[i_] == 'e' || s_[i_] == 'E')) {
            ++i_;
            if (!at_end() && (s_[i_] == '+' || s_[i_] == '-')) ++i_;
            if (at_end() || !is_digit(s_[i_])) unexpected("a digit in the exponent");
            while (!at_end() && is_digit(s_[i_])) ++i_;
        }
        // from_chars does not depend on the system locale (stod does).
        double d = 0;
        const auto [ptr, ec] = std::from_chars(s_.data() + start, s_.data() + i_, d);
        if (ec != std::errc{} || ptr != s_.data() + i_) fail_at(start, "number out of range");
        return d;
    }

    // --- strings ---

    unsigned hex4() {
        unsigned v = 0;
        for (int k = 0; k < 4; ++k) {
            if (at_end()) unexpected("4 hexadecimal digits after \\u");
            const char c = s_[i_];
            unsigned d;
            if (c >= '0' && c <= '9') d = static_cast<unsigned>(c - '0');
            else if (c >= 'a' && c <= 'f') d = static_cast<unsigned>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') d = static_cast<unsigned>(c - 'A' + 10);
            else unexpected("4 hexadecimal digits after \\u");
            v = v * 16 + d;
            ++i_;
        }
        return v;
    }

    static void append_utf8(std::string& out, std::uint32_t cp) {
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

    std::string string() {
        ++i_;  // "
        std::string out;
        for (;;) {
            if (at_end()) fail("unterminated string");
            const char c = s_[i_];
            if (c == '"') {
                ++i_;
                return out;
            }
            if (static_cast<unsigned char>(c) < 0x20) fail("unescaped control character in string");
            if (c != '\\') {
                out += c;
                ++i_;
                continue;
            }
            const std::size_t esc = i_;
            ++i_;  // backslash
            if (at_end()) fail("unterminated string");
            const char e = s_[i_];
            switch (e) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    ++i_;
                    std::uint32_t cp = hex4();
                    if (cp >= 0xD800 && cp <= 0xDBFF) {  // high surrogate: must be followed by its pair
                        if (s_.substr(i_, 2) != "\\u") fail_at(esc, "high surrogate \\u without its pair");
                        i_ += 2;
                        const std::uint32_t lo = hex4();
                        if (lo < 0xDC00 || lo > 0xDFFF) fail_at(esc, "high surrogate \\u followed by an invalid value");
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                        fail_at(esc, "low surrogate \\u without a preceding high surrogate");
                    }
                    append_utf8(out, cp);
                    continue;  // hex4 already left i_ after the last digit
                }
                default: fail_at(esc, std::string("invalid escape '\\") + e + "'");
            }
            ++i_;
        }
    }
};

void write_string(std::string& out, const std::string& s) {
    static constexpr char hex[] = "0123456789abcdef";
    out += '"';
    for (std::size_t i = 0; i < s.size();) {
        const auto c = static_cast<unsigned char>(s[i]);
        if (c >= 0x80) {  // UTF-8 is kept as is; what is not (the output of a program, say) would ruin the whole file
            const std::size_t length = utf8_character(s, i);
            if (length > 0) out.append(s, i, length);
            else out += "\xEF\xBF\xBD";  // U+FFFD, the replacement character
            i += std::max<std::size_t>(length, 1);
            continue;
        }
        ++i;
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    out += "\\u00";
                    out += hex[c >> 4];
                    out += hex[c & 15];
                } else {
                    out += static_cast<char>(c);
                }
        }
    }
    out += '"';
}

void write_value(std::string& out, const Json& j) {
    struct Visitor {
        std::string& out;
        void operator()(std::nullptr_t) const { out += "null"; }
        void operator()(bool b) const { out += b ? "true" : "false"; }
        void operator()(double d) const {
            if (!std::isfinite(d)) {
                out += "null";
                return;
            }
            char buf[32];
            const auto r = std::to_chars(buf, buf + sizeof buf, d);  // the shortest form that reads back the same
            out.append(buf, r.ptr);
        }
        void operator()(const std::string& s) const { write_string(out, s); }
        void operator()(const Json::Array& a) const {
            out += '[';
            for (std::size_t k = 0; k < a.size(); ++k) {
                if (k) out += ',';
                write_value(out, a[k]);
            }
            out += ']';
        }
        void operator()(const Json::Object& o) const {
            out += '{';
            for (std::size_t k = 0; k < o.size(); ++k) {
                if (k) out += ',';
                write_string(out, o[k].first);
                out += ':';
                write_value(out, o[k].second);
            }
            out += '}';
        }
    };
    std::visit(Visitor{out}, j.v);
}

void write_pretty(std::string& out, const Json& j, int indent) {
    const Json::Object* object = as_object(&j);
    if (!object || object->empty()) return write_value(out, j);
    out += "{";
    for (std::size_t i = 0; i < object->size(); ++i) {
        const auto& [key, value] = (*object)[i];
        out += i ? ",\n" : "\n";
        out.append(static_cast<std::size_t>(indent) + 2, ' ');
        write_string(out, key);
        out += ": ";
        write_pretty(out, value, indent + 2);
    }
    out += "\n";
    out.append(static_cast<std::size_t>(indent), ' ');
    out += "}";
}

}  // namespace

const Json* get(const Json& j, std::string_view key) {
    const Json::Object* object = as_object(&j);
    return object ? get(*object, key) : nullptr;
}

const Json* get(const Json::Object& object, std::string_view key) {
    for (const auto& [name, value] : object) {
        if (name == key) return &value;
    }
    return nullptr;
}

std::string string_or(const Json& j, std::string_view key, std::string_view fallback) {
    const std::string* s = as_string(get(j, key));
    return s ? *s : std::string(fallback);
}

int int_or(const Json& j, std::string_view key, int fallback) {
    const double* n = as_number(get(j, key));
    return n ? static_cast<int>(*n) : fallback;
}

bool bool_or(const Json& j, std::string_view key, bool fallback) {
    const bool* b = as_bool(get(j, key));
    return b ? *b : fallback;
}

void set(Json::Object& object, std::string_view key, Json value) {
    for (auto& [name, current] : object) {
        if (name == key) {
            current = std::move(value);
            return;
        }
    }
    object.emplace_back(key, std::move(value));
}

double rounded(double d, int decimals) {
    const double scale = std::pow(10.0, decimals);
    return std::round(d * scale) / scale;
}

Result<Json> parse(std::string_view text) {
    try {
        return Parser(text).document();
    } catch (const ParseFailure& f) {
        return std::unexpected(f.error);
    }
}

std::string dump(const Json& value) {
    std::string out;
    write_value(out, value);
    return out;
}

std::string dump_pretty(const Json& value) {
    std::string out;
    write_pretty(out, value, 0);
    return out;
}

}  // namespace rudo
