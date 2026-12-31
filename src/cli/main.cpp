// main.cpp · entry point of `rudo`: picks the command. Each command lives in its cmd_*.cpp.
#include <cstdio>
#include <string>
#include <string_view>

#include "cli/usage.hpp"
#include "core/host.hpp"
#include "core/version.hpp"
#include "platform/console.hpp"

int main(int argc, char** argv) {
    const rudo::Console console;
    const std::string_view name = argc < 2 ? "help" : argv[1];
    for (const rudo::cli::Command& command : rudo::cli::commands()) {
        if (command.name == name) return command.run(argc, argv);
    }
    if (name == "help" || name == "--help" || name == "-h") return rudo::cli::help();
    if (name != "--version") return rudo::cli::usage(name, {"`" + std::string(name) + "` is not a command of rudo."});
    std::printf("rudo %s (%s %s)\n", std::string(rudo::rudo_version()).c_str(), rudo::kPlatform, rudo::kArchitecture);
    return 0;
}
