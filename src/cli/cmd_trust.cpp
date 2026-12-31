// cmd_trust.cpp · `rudo trust <program>...`: accepts programs of rudo.json that have changed, by
// writing the fingerprint they have now. Without it, a flow refuses to run them.
#include <string>

#include "cli/commands.hpp"
#include "cli/exit_codes.hpp"
#include "cli/screen.hpp"
#include "cli/session.hpp"
#include "cli/usage.hpp"
#include "project/programs.hpp"

namespace rudo::cli {
namespace {

Result<void> trust(const std::vector<std::string>& names, const Options& options) {
    Result<std::optional<ProjectConfig>> project = read_project({}, options);
    if (!project) return std::unexpected(project.error());
    if (!*project) return fail(std::string("There is no ") + kProjectFile + " in this folder or its parents. Give one with --config.");
    ProjectConfig& config = **project;
    std::optional<std::string> text = read_file(config.file);
    if (!text) return fail("Cannot open `" + to_utf8(config.file) + "`.");

    for (const std::string& name : names) {  // all of them, before writing anything
        const auto it = config.programs.find(name);
        if (it == config.programs.end()) return fail("Program `" + name + "` is not in " + to_utf8(config.file) + ".");
        text = repin_program(config, *text, name);
        if (!text) return fail("Cannot read `" + to_utf8(it->second.path) + "`.");
    }
    if (const Result<void> written = write_file(config.file, *text); !written) return written;
    for (const std::string& name : names) {
        const AllowedProgram& program = config.programs.at(name);
        print(style().green(kGood) + " " + style().bold(name) + "  accepted as it is now  " +
              style().dim(shown(program.path) + ", sha256 " + program.sha256.substr(0, 12) + "…"));
    }
    return {};
}

}  // namespace

int cmd_trust(int argc, char** argv) {
    constexpr std::size_t kNoLimit = 10000;
    const Result<Args> args = Args::parse(argc, argv, {.options = {"--config"}, .min_positional = 1, .max_positional = kNoLimit});
    if (!args) return usage(argv[1], args.error());
    const Result<Options> options = read_options(*args);
    if (!options) return report(options.error());
    const Result<void> done = trust(args->positional(), *options);
    return done ? kExitOk : report(done.error());
}

}  // namespace rudo::cli
