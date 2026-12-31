#include "lang/program.hpp"

#include <algorithm>

#include "core/text.hpp"
#include "lang/schema.hpp"

namespace rudo {

OutputField OutputField::item() const {
    OutputField one = *this;
    one.name.clear();
    one.type = elem;
    one.max_items = 0;
    return one;
}

OutputField OutputField::list_of(OutputField item, int max_items) {
    item.elem = item.type;
    item.type = FieldType::List;
    item.max_items = max_items;
    return item;
}

std::optional<OutputField> common_type(const OutputField& a, const OutputField& b) {
    if (a.type != b.type) return std::nullopt;
    if (a.is_list()) {
        const auto item = common_type(a.item(), b.item());
        if (!item) return std::nullopt;
        OutputField list = OutputField::list_of(*item, std::max(a.max_items, b.max_items));
        list.name = a.name;
        return list;
    }
    OutputField common = a;
    for (const std::string& option : b.options) {
        if (std::find(common.options.begin(), common.options.end(), option) == common.options.end()) common.options.push_back(option);
    }
    if (a.type == FieldType::Object) {
        if (a.fields.size() != b.fields.size()) return std::nullopt;
        for (std::size_t i = 0; i < a.fields.size(); ++i) {
            const auto field = common_type(a.fields[i], b.fields[i]);
            if (!field || a.fields[i].name != b.fields[i].name) return std::nullopt;
            common.fields[i] = *field;
        }
    }
    return common;
}

bool fits(const OutputField& from, const OutputField& to) {
    if (to.type == FieldType::String) return from.type == FieldType::String || from.type == FieldType::Enum;
    if (from.type != to.type) return false;
    switch (to.type) {
        case FieldType::Enum:
            return std::all_of(from.options.begin(), from.options.end(),
                               [&](const std::string& o) { return std::find(to.options.begin(), to.options.end(), o) != to.options.end(); });
        case FieldType::List: return from.max_items <= to.max_items && fits(from.item(), to.item());
        case FieldType::Object:
            return from.fields.size() == to.fields.size() && std::all_of(to.fields.begin(), to.fields.end(), [&](const OutputField& wanted) {
                       const auto given = std::find_if(from.fields.begin(), from.fields.end(), [&](const OutputField& f) { return f.name == wanted.name; });
                       return given != from.fields.end() && fits(*given, wanted);
                   });
        default: return true;
    }
}

std::string to_flow(const OutputField& type) {
    switch (type.type) {
        case FieldType::String: return "string";
        case FieldType::Number: return "number";
        case FieldType::Bool: return "bool";
        case FieldType::Enum: return "enum(\"" + join(type.options, "\", \"") + "\")";
        case FieldType::Object: return to_flow(type.fields);
        case FieldType::List: return "list(" + to_flow(type.item()) + ", " + std::to_string(type.max_items) + ")";
    }
    return "?";
}

std::string to_flow(const std::vector<OutputField>& fields) {
    std::vector<std::string> parts;
    for (const OutputField& f : fields) parts.push_back(f.name + ": " + to_flow(f));
    return "{ " + join(parts) + " }";
}

const char* type_name(FieldType t) {
    switch (t) {
        case FieldType::String: return "a text";
        case FieldType::Number: return "a number";
        case FieldType::Bool: return "a bool";
        case FieldType::Enum: return "an enum";
        case FieldType::Object: return "an object";
        case FieldType::List: return "a list";
    }
    return "?";
}

int Program::index_of(std::string_view step_name) const {
    const auto it = std::find_if(steps.begin(), steps.end(), [&](const Step& s) { return s.name == step_name; });
    return it == steps.end() ? -1 : static_cast<int>(it - steps.begin());
}

void for_each_step(const Program& program, const std::function<void(const Step&)>& visit) {
    for (const Step& s : program.steps) {
        visit(s);
        if (s.called) for_each_step(std::as_const(*s.called), visit);
    }
}

void for_each_step(Program& program, const std::function<void(Step&)>& visit) {
    for (Step& s : program.steps) {
        visit(s);
        if (s.called) for_each_step(*s.called, visit);
    }
}

std::string step_identity(const Step& s, ProgramFiles files) {
    std::string id;
    // The prompt and the schema carry the shared texts and types, which are declared outside the step.
    for (const std::string& part : {s.model, s.fallback_model.value_or(""), s.context_text, s.prompt, s.stdin_text, dump(to_json_schema(s.output))}) {
        id += part;
        id += '\0';
    }
    if (files == ProgramFiles::Count && !s.exec_sha256.empty()) id += s.exec_sha256 + '\0';
    if (s.called) id += program_identity(*s.called, files);
    return id;
}

std::string program_identity(const Program& program, ProgramFiles files) {
    std::string id = program.text;
    for (const Step& s : program.steps) id += '\0' + step_identity(s, files);
    return id;
}

std::optional<ExprType> expr_type_of(const OutputField& f) {
    switch (f.type) {
        case FieldType::Number: return ExprType::Number;
        case FieldType::Bool: return ExprType::Bool;
        case FieldType::List: return ExprType::List;
        case FieldType::String:
        case FieldType::Enum: return ExprType::String;
        case FieldType::Object: return std::nullopt;
    }
    return std::nullopt;
}

}  // namespace rudo
