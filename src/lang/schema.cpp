#include "lang/schema.hpp"

#include <algorithm>

#include "core/text.hpp"

namespace rudo {
namespace {

Json::Object object_schema(const std::vector<OutputField>& fields);

Json::Object value_schema(const OutputField& f) {
    switch (f.type) {
        case FieldType::String: return {{"type", "string"}};
        case FieldType::Number: return {{"type", "number"}};
        case FieldType::Bool: return {{"type", "boolean"}};
        case FieldType::Enum: return {{"type", "string"}, {"enum", Json::Array(f.options.begin(), f.options.end())}};
        case FieldType::Object: return object_schema(f.fields);
        case FieldType::List: return {{"type", "array"}, {"items", value_schema(f.item())}, {"maxItems", f.max_items}};
    }
    return {};
}

Json::Object object_schema(const std::vector<OutputField>& fields) {
    Json::Object properties;
    Json::Array required;
    for (const OutputField& f : fields) {
        properties.emplace_back(f.name, value_schema(f));
        required.push_back(f.name);
    }
    return {{"type", "object"}, {"properties", std::move(properties)}, {"required", std::move(required)}, {"additionalProperties", false}};
}

// How to name the type of a JSON value in a message.
std::string kind_name(const Json& j) {
    static constexpr const char* kNames[] = {"null", "a bool", "a number", "a text", "a list", "an object"};
    return kNames[j.v.index()];
}

// Collects the problems of a value. `where` names it: "field `total`", "item 2 of `lines`".
class ResponseChecker {
public:
    std::vector<std::string> problems;

    void check_object(const Json& value, const std::vector<OutputField>& fields, const std::string& of) {
        std::vector<std::string> declared;
        for (const OutputField& f : fields) {
            declared.push_back(f.name);
            const std::string where = "field `" + f.name + "`" + of;
            if (const Json* v = get(value, f.name)) check_value(*v, f, where);
            else problems.push_back("missing " + where);
        }
        std::vector<std::string> seen;
        for (const auto& [name, v] : *as_object(&value)) {
            if (std::find(declared.begin(), declared.end(), name) == declared.end()) {
                problems.push_back("unexpected field `" + name + "`" + of + " (declared: " + join(declared) + ")");
            }
            if (std::find(seen.begin(), seen.end(), name) != seen.end()) problems.push_back("field `" + name + "`" + of + " is repeated");
            seen.push_back(name);
        }
    }

private:
    void check_value(const Json& v, const OutputField& f, const std::string& where) {
        const auto must_be = [&](const std::string& what) { problems.push_back(where + " must be " + what + ", but it is " + kind_name(v)); };
        switch (f.type) {
            case FieldType::String:
                if (!as_string(&v)) must_be("a text");
                break;
            case FieldType::Number:
                if (!as_number(&v)) must_be("a number");
                break;
            case FieldType::Bool:
                if (!as_bool(&v)) must_be("a bool (true or false)");
                break;
            case FieldType::Enum: {
                const std::string options = "one of `" + join(f.options, "`, `") + "`";
                const std::string* text = as_string(&v);
                if (!text) must_be(options);
                else if (std::find(f.options.begin(), f.options.end(), *text) == f.options.end()) {
                    problems.push_back(where + " must be " + options + ", but it is `" + *text + "`");
                }
                break;
            }
            case FieldType::Object:
                if (as_object(&v)) check_object(v, f.fields, " of " + where);
                else must_be("an object");
                break;
            case FieldType::List: check_list(v, f, where); break;
        }
    }

    void check_list(const Json& v, const OutputField& f, const std::string& where) {
        const Json::Array* items = as_array(&v);
        if (!items) return problems.push_back(where + " must be a list, but it is " + kind_name(v));
        if (items->size() > static_cast<std::size_t>(f.max_items)) {
            return problems.push_back(where + " has " + std::to_string(items->size()) + " items and the maximum is " + std::to_string(f.max_items));
        }
        const OutputField item = f.item();
        const std::size_t before = problems.size();
        for (std::size_t i = 0; i < items->size() && problems.size() == before; ++i) {  // one wrong item is enough: the retry repeats the whole list
            check_value((*items)[i], item, "item " + std::to_string(i + 1) + " of `" + f.name + "`");
        }
    }
};

}  // namespace

Json to_json_schema(const std::vector<OutputField>& fields) { return object_schema(fields); }

std::optional<std::string> validate_response(const Json& response, const std::vector<OutputField>& fields) {
    if (!as_object(&response)) return "expected a JSON object, but it is " + kind_name(response);
    ResponseChecker checker;
    checker.check_object(response, fields, "");
    if (checker.problems.empty()) return std::nullopt;
    return join(checker.problems, "; ");
}

}  // namespace rudo
