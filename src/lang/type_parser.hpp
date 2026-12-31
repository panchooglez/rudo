// type_parser.hpp · reads the types of a .flow: `output = { … }`, `input = { … }` and `type name = …`.
//
//   fields = "{" IDENT ":" type { "," IDENT ":" type } "}" ;
//   type   = "string" | "number" | "bool" | "enum" "(" STRING { "," STRING } ")"
//          | "list" "(" ( type | fields ) "," NUMBER ")" | NAME ;            NAME = one declared with `type`
#pragma once

#include <map>
#include <string>
#include <vector>

#include "lang/syntax.hpp"

namespace rudo {

// The types declared at flow level, by name.
using NamedTypes = std::map<std::string, OutputField>;

// Words with a meaning in expressions or templates: no field, text or type can be called like them.
bool is_reserved_word(std::string_view word);

// The value of `output = { … }` or `input = { … }`. `field` is that word, for the messages.
std::vector<OutputField> read_fields(SyntaxReader& reader, const NamedTypes& named, const std::string& field);
OutputField read_type(SyntaxReader& reader, const NamedTypes& named);

}  // namespace rudo
