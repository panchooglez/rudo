// template.hpp · fills in prompts and stdin: `{input}`, `{step.field}` and escaped braces.
//
// A single pass: whatever an inserted value carries is not interpreted again, so a
// text containing "{extract.total}" injects nothing.
#pragma once

#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace rudo {

// Replaces the placeholders of a template: {input} and {step.field} are requested from `resolve`;
// {{ and }} become literal braces. A single pass: the contents of a value are never interpreted again.
using RefResolver = std::function<std::optional<std::string>(const std::string&)>;

std::string render_template(std::string_view tmpl, const RefResolver& resolve);

}  // namespace rudo
