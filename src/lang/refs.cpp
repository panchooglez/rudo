#include "lang/refs.hpp"

#include <algorithm>

#include "core/text.hpp"

namespace rudo {

std::vector<std::string> alternatives(std::string_view ref) {
    std::vector<std::string> parts;
    for (;;) {
        const std::size_t bar = ref.find('|');
        parts.emplace_back(trim(ref.substr(0, bar)));
        if (bar == std::string_view::npos) return parts;
        ref.remove_prefix(bar + 1);
    }
}

bool is_field_reference(std::string_view ref) {
    const std::vector<std::string> parts = alternatives(ref);
    return std::all_of(parts.begin(), parts.end(), [](std::string_view part) {
        const std::size_t dot = part.find('.');
        return dot != std::string_view::npos && is_identifier(part.substr(0, dot)) && is_identifier(part.substr(dot + 1));
    });
}

const Json* find_ref(const Json& scope, std::string_view ref) {
    const Json::Object* values = as_object(&scope);
    return values ? find_ref(*values, ref) : nullptr;
}

const Json* find_ref(const Json::Object& scope, std::string_view ref) {
    for (const std::string& part : alternatives(ref)) {
        if (const Json* value = get(scope, part)) return value;
    }
    return nullptr;
}

std::string take_reference(TokenCursor& cursor) {
    std::string ref = cursor.next().text;
    while (cursor.symbol("|")) {
        cursor.next();
        const Token& other = cursor.peek();
        if (other.kind != Tok::Ident) syntax_error(other, "expected another `step.field` after `|`, found " + describe(other));
        ref += " | " + cursor.next().text;
    }
    return ref;
}

}  // namespace rudo
