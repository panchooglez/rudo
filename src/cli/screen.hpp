// screen.hpp · how the commands write for people: colour only in a terminal, aligned columns, short paths.
// The text says the same without colour, so it can be redirected to a file.
#pragma once

#include <string>
#include <string_view>

#include "core/json.hpp"
#include "core/paths.hpp"
#include "core/style.hpp"
#include "lang/program.hpp"
#include "platform/console.hpp"

namespace rudo::cli {

// What is known of stdout, and its style.
const Terminal& screen();
const Style& style();

// Writes a line to stdout at once, so it does not get out of order with stderr.
void print(std::string_view line = "");

// "78.6 %"
std::string percent(double ratio);
// "██████████░░░░░░░░░░"
std::string bar(double ratio);

// A path relative to the current folder if it is inside it.
std::string shown(const fs::path& path);

// The fields of a response in one line: `supplier: ACME · total: 121`. With `width`, only what fits in it.
std::string response_line(const Json& response, std::size_t width);

// What one input of a flow is ("a line of a file") and a command to try it.
struct InputHelp {
    std::string what, example;
};
// With `samples`, a folder with inputs, the command uses it.
InputHelp input_help(const std::string& flow_name, const Program& program, const fs::path& samples = {});

}  // namespace rudo::cli
