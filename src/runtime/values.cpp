#include "runtime/values.hpp"

#include <algorithm>
#include <optional>

#include "core/text.hpp"
#include "lang/expr_eval.hpp"
#include "lang/refs.hpp"
#include "lang/template.hpp"

namespace rudo {

std::string as_text(const Json& v) {
    if (const auto* s = as_string(&v)) return *s;
    if (const auto* d = as_number(&v)) return show_number(*d);
    const Json::Array* items = as_array(&v);
    if (!items) return dump(v);
    std::vector<std::string> lines;
    for (const Json& item : *items) {
        std::string line = as_text(item);
        std::replace_if(line.begin(), line.end(), [](char c) { return c == '\n' || c == '\r'; }, ' ');
        lines.push_back(std::move(line));
    }
    return join(lines, "\n");
}

std::string render(std::string_view text, const std::string& input, const Json& scope) {
    return render_template(text, [&](const std::string& name) -> std::optional<std::string> {
        if (name == "input") return input;
        if (const Json* value = find_ref(scope, name)) return as_text(*value);
        return std::nullopt;
    });
}

std::string build_data(const std::vector<DataField>& fields, const std::string& input, const Json& scope) {
    Json::Object object;
    for (const DataField& f : fields) {
        if (f.ref.empty()) object.emplace_back(f.name, f.literal);
        else if (const Json* value = find_ref(scope, f.ref)) object.emplace_back(f.name, *value);
        else if (f.ref == "input") object.emplace_back(f.name, input);  // a flow that takes a text
    }
    return dump(object);
}

}  // namespace rudo
