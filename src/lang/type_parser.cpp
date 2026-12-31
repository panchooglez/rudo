#include "lang/type_parser.hpp"

#include <algorithm>
#include <array>

#include "core/text.hpp"

namespace rudo {
namespace {

std::vector<OutputField> read_field_list(SyntaxReader& reader, const NamedTypes& named, const std::string& what);

void read_enum_values(SyntaxReader& reader, OutputField& type) {
    type.type = FieldType::Enum;
    reader.take_symbol("(", "expected '(' after `enum`");
    do {
        const Token& value = reader.take_quoted("`enum` expects quoted values, as in enum(\"a\", \"b\")");
        if (std::find(type.options.begin(), type.options.end(), value.text) != type.options.end()) {
            reader.error(value, "value `" + value.text + "` is repeated in the enum");
        } else {
            type.options.push_back(value.text);
        }
    } while (reader.another_item(")"));
}

// The fields of `{ name: string, amount: number }` as the item of a list.
OutputField read_object(SyntaxReader& reader, const NamedTypes& named) {
    OutputField object;
    object.type = FieldType::Object;
    object.fields = read_field_list(reader, named, "an object");
    for (const OutputField& f : object.fields) {
        if (f.is_list()) reader.error(f.line, f.col, "field `" + f.name + "` of an item must be a plain value: there are no lists inside lists");
    }
    return object;
}

// list(<type>, <maximum>)
OutputField read_list(SyntaxReader& reader, const NamedTypes& named) {
    reader.take_symbol("(", "expected '(' after `list`, as in list(string, 8)");
    const Token& at = reader.peek();
    OutputField item;
    if (reader.cursor.symbol("{")) {
        item = read_object(reader, named);
    } else {
        if (at.kind != Tok::Ident) reader.expected("`list` expects the type of its items (string, number, bool, enum or { … })");
        item = read_type(reader, named);
        if (item.is_list()) syntax_error(at, "a list cannot contain lists");
    }
    reader.take_symbol(",", "`list` needs a maximum number of items, as in list(string, 8)");
    const std::optional<int> maximum = reader.take_integer_between("list", 1, kMaxListItems, "the maximum of a list");
    reader.take_symbol(")", "expected ')' to close `list`");
    return OutputField::list_of(std::move(item), maximum.value_or(1));
}

// `what` begins the messages ("`output`").
std::vector<OutputField> read_field_list(SyntaxReader& reader, const NamedTypes& named, const std::string& what) {
    reader.take_symbol("{", what + " expects a list in braces, such as { total: number }");
    if (reader.cursor.symbol("}")) syntax_error(reader.peek(), what + " needs at least one field, such as { total: number }");

    std::vector<OutputField> fields;
    do {
        const Token& name = reader.take_identifier("expected a field name");
        if (is_reserved_word(name.text)) {
            reader.error(name, "`" + name.text + "` is a reserved word of the language and cannot be the name of a field");
        } else if (!is_identifier(name.text)) {
            reader.error(name, "the name of a field cannot contain dots (`" + name.text + "`)");
        }
        reader.take_symbol(":", "expected ':' after `" + name.text + "`");
        const Token& type_at = reader.peek();
        OutputField field = read_type(reader, named);
        if (field.type == FieldType::Object) {
            reader.error(type_at, "an object can only be the item of a list, as in list({ name: string }, 8)");
        }
        field.name = name.text;
        field.line = name.line;
        field.col = name.col;
        const auto previous = std::find_if(fields.begin(), fields.end(), [&](const OutputField& f) { return f.name == field.name; });
        if (previous == fields.end()) {
            fields.push_back(std::move(field));
        } else {
            reader.error(name, "field `" + name.text + "` is repeated in " + what + " (already defined on line " + std::to_string(previous->line) + ")");
        }
    } while (reader.another_item("}"));
    return fields;
}

}  // namespace

bool is_reserved_word(std::string_view word) {
    static constexpr std::array<std::string_view, 9> kWords{"and", "or", "not", "true", "false", "abs", "len", "item", "split"};
    return std::find(kWords.begin(), kWords.end(), word) != kWords.end();
}

std::vector<OutputField> read_fields(SyntaxReader& reader, const NamedTypes& named, const std::string& field) {
    return read_field_list(reader, named, "`" + field + "`");
}

OutputField read_type(SyntaxReader& reader, const NamedTypes& named) {
    if (reader.cursor.symbol("{")) return read_object(reader, named);
    const Token& name = reader.take_identifier("expected a type (string, number, bool or enum(\"a\", \"b\"))");
    OutputField type;
    if (name.text == "string") {
        type.type = FieldType::String;
    } else if (name.text == "number") {
        type.type = FieldType::Number;
    } else if (name.text == "bool") {
        type.type = FieldType::Bool;
    } else if (name.text == "enum") {
        read_enum_values(reader, type);
    } else if (name.text == "list") {
        type = read_list(reader, named);
    } else if (const auto it = named.find(name.text); it != named.end()) {
        type = it->second;
    } else {
        syntax_error(name, "type `" + name.text + "` is unknown (valid types: string, number, bool, enum(\"a\", \"b\"), list(string, 8), or one declared with `type`)");
    }
    return type;
}

}  // namespace rudo
