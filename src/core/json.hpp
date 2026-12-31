// json.hpp · a small JSON reader and writer. Standard library only.
#pragma once

#include <concepts>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "core/error.hpp"

namespace rudo {

// A JSON value. Texts, numbers, booleans, arrays and objects convert to it on their own:
//   Json::Object{{"id", id}, {"attempts", 2}, {"accepted", true}}
struct Json {
    using Array = std::vector<Json>;
    using Object = std::vector<std::pair<std::string, Json>>;  // keeps insertion order

    std::variant<std::nullptr_t, bool, double, std::string, Array, Object> v;

    Json() = default;
    Json(std::nullptr_t) {}
    template <std::same_as<bool> B>  // only a real bool: a pointer must not become `true`
    Json(B b) : v(b) {}
    template <class N>
        requires(std::integral<N> || std::floating_point<N>) && (!std::same_as<N, bool>)
    Json(N n) : v(static_cast<double>(n)) {}
    Json(const char* s) : v(std::string(s)) {}
    Json(std::string_view s) : v(std::string(s)) {}
    Json(std::string s) : v(std::move(s)) {}
    Json(Array a) : v(std::move(a)) {}
    Json(Object o) : v(std::move(o)) {}

    bool is_null() const { return std::holds_alternative<std::nullptr_t>(v); }

    // Structural equality. Objects are compared respecting key order.
    friend bool operator==(const Json& a, const Json& b) { return a.v == b.v; }
};

// Deepest nesting accepted when reading.
inline constexpr int kMaxDepth = 64;

// Reads a complete JSON document (strict RFC 8259).
// Rejects trailing commas, NaN/Infinity, leading zeros, trailing text,
// unescaped control characters, lone \u surrogates and nesting > kMaxDepth.
// Errors carry line and column (1-based; the column counts bytes).
// Repeated keys of an object are kept as they are.
Result<Json> parse(std::string_view text);

// Writes a value as compact JSON. Contract: parse(dump(x)) == x.
// Numbers use the shortest form that reads back as the same double.
// NaN and infinities do not exist in JSON: they are written as null.
std::string dump(const Json& value);

// Indented JSON, for files that people edit.
std::string dump_pretty(const Json& value);

// Read-only accessors. They return nullptr if the value is not of the requested type
// or the key does not exist, so they can be chained without checking each step:
//   as_string(get(reply, "error"))
// With repeated keys, `get` returns the first one.
const Json* get(const Json& j, std::string_view key);
const Json* get(const Json::Object& object, std::string_view key);
inline const std::string* as_string(const Json* j) { return j ? std::get_if<std::string>(&j->v) : nullptr; }
inline const double* as_number(const Json* j) { return j ? std::get_if<double>(&j->v) : nullptr; }
inline const bool* as_bool(const Json* j) { return j ? std::get_if<bool>(&j->v) : nullptr; }
inline const Json::Array* as_array(const Json* j) { return j ? std::get_if<Json::Array>(&j->v) : nullptr; }
inline const Json::Object* as_object(const Json* j) { return j ? std::get_if<Json::Object>(&j->v) : nullptr; }

// A field of an object, or `fallback` if it is missing or of another type.
std::string string_or(const Json& j, std::string_view key, std::string_view fallback);
int int_or(const Json& j, std::string_view key, int fallback);
bool bool_or(const Json& j, std::string_view key, bool fallback);

// Replaces the value of `key`, or adds it at the end.
void set(Json::Object& object, std::string_view key, Json value);

// `d` with at most that many decimals, for written measurements.
double rounded(double d, int decimals);

}  // namespace rudo
