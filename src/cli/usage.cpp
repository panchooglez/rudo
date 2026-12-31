#include "cli/usage.hpp"

#include <algorithm>
#include <cstdio>
#include <string>

#include "cli/commands.hpp"
#include "cli/exit_codes.hpp"
#include "cli/screen.hpp"
#include "core/text.hpp"
#include "core/version.hpp"

namespace rudo::cli {
namespace {

constexpr Command kCommands[] = {
    {"new", cmd_new, "<folder>", "creates a project with an example that works"},
    {"doctor", cmd_doctor, "[<flow>...]", "checks the project, or some flows, and this computer; runs nothing"},
    {"run", cmd_run, "<flow> <input>", "processes a file, a folder, or stdin with `-`"},
    {"test", cmd_test, "[<flow> [<cases>]]", "measures how often the flows are right"},
    {"explain", cmd_explain, "<output> <input>", "what happened to an input, step by step"},
    {"compare", cmd_compare, "<measurements> <A> <B>", "is a flow better than another, or was it luck?"},
    {"trust", cmd_trust, "<program>...", "accepts a program of rudo.json that you have changed"},
};

struct Option {
    std::string_view name, summary;
};
struct OptionGroup {
    std::string_view title;
    std::span<const Option> options;
};

constexpr Option kDoctor[] = {
    {"--static", "looks only at the files: not at Ollama, the models or the programs"},
    {"--engine, --config, --json", "as in run"},
};
constexpr Option kRunAndTest[] = {
    {"--model <name>=<model>", "another model for a name of rudo.json; in test, several for one name compares them"},
    {"--engine <engine>", "ollama[:port] or replay:<trace> (or RUDO_ENGINE); ollama by default"},
    {"--config <rudo.json>", "another project file"},
    {"--seed <n>", "another seed: another version in steps with temperature"},
    {"--model-timeout <seconds>", "how long a call to the model can take; 300 by default"},
    {"--trace <file>", "records each call with its full prompt"},
    {"--resume-uncertain <what>", "retry or skip: what to do with a `once` step left half done"},
    {"--json", "one JSON event per line on stdout, for other programs"},
};
constexpr Option kRun[] = {
    {"--out <file>", "where to store the results"},
    {"--progress", "with --json, one more event per step"},
};
constexpr Option kTest[] = {
    {"--min-acc <0.9>", "exits with 2 below that accuracy"},
    {"--out <file>", "where to store the measurement"},
    {"--record, --replay", "records the responses of the model, or tests with them and without a model"},
    {"--allow-once", "allows steps with `effects = once`"},
};
constexpr Option kExplain[] = {
    {"--trace <file>", "adds the prompts and responses recorded by `run --trace`"},
};
constexpr OptionGroup kGroups[] = {
    {"Options of run and test", kRunAndTest}, {"Options of run", kRun}, {"Options of test", kTest}, {"Options of doctor", kDoctor}, {"Options of explain", kExplain},
};

void print_entry(const std::string& name, std::string_view summary) {
    constexpr std::size_t kWidth = 34;
    print("  " + style().cyan(pad_right(name, kWidth)) + std::string(summary));
}

}  // namespace

std::span<const Command> commands() { return kCommands; }

int help() {
    print(style().bold("rudo " + std::string(rudo_version())) + " · code and small models, in the same flow");
    print("\n" + style().bold("Commands"));
    for (const Command& c : kCommands) print_entry(std::string(c.name) + " " + std::string(c.arguments), c.summary);
    print_entry("--version", "the version of rudo");
    print("\nA <flow> is a file (invoices.flow) or, inside a project, a name: `extract` is flows/extract.flow.");
    for (const OptionGroup& group : kGroups) {
        print("\n" + style().bold(group.title));
        for (const Option& option : group.options) print_entry(std::string(option.name), option.summary);
    }
    return kExitOk;
}

int usage(std::string_view command, const Error& error) {
    std::fprintf(stderr, "%s\n\n", error.msg.c_str());
    const auto* const c = std::find_if(std::begin(kCommands), std::end(kCommands), [&](const Command& known) { return known.name == command; });
    if (c != std::end(kCommands)) std::fprintf(stderr, "  rudo %s %s\n\n", std::string(c->name).c_str(), std::string(c->arguments).c_str());
    std::fprintf(stderr, "See every command and option with: rudo help\n");
    return kExitUsage;
}

}  // namespace rudo::cli
