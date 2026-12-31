// usage.hpp · the commands, with what each one does, and the help.
#pragma once

#include <span>
#include <string_view>

#include "core/error.hpp"

namespace rudo::cli {

struct Command {
    std::string_view name;
    int (*run)(int argc, char** argv);
    std::string_view arguments, summary;
};
std::span<const Command> commands();

// `rudo help`: everything, on stdout.
int help();

// Tells on stderr what is wrong with the arguments of a command and how it is used. Returns kExitUsage.
int usage(std::string_view command, const Error& error);

}  // namespace rudo::cli
