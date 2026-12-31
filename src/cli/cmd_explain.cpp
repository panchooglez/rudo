// cmd_explain.cpp · `rudo explain <output.jsonl> <input> [--trace t.jsonl]`.
#include <cstdio>
#include <string>

#include "cli/args.hpp"
#include "cli/commands.hpp"
#include "cli/exit_codes.hpp"
#include "cli/screen.hpp"
#include "cli/usage.hpp"
#include "core/paths.hpp"
#include "runtime/explain.hpp"

namespace rudo::cli {

int cmd_explain(int argc, char** argv) {
    const Result<Args> args = Args::parse(argc, argv, {.options = {"--trace"}, .min_positional = 2, .max_positional = 2});
    if (!args) return usage(argv[1], args.error());
    const std::string output_path = args->at(0), id = args->at(1), trace_path = args->value("--trace");

    const auto output = read_file(from_utf8(output_path));
    if (!output) return report({"Cannot open `" + output_path + "`."});
    const auto trace = trace_path.empty() ? std::string() : read_file(from_utf8(trace_path));
    if (!trace) return report({"Cannot open the trace `" + trace_path + "`."});
    const std::string text = explain_input(*output, *trace, id, style());
    if (text.empty()) return report({"Input `" + id + "` is not in " + output_path + "."});
    std::fputs(text.c_str(), stdout);
    return kExitOk;
}

}  // namespace rudo::cli
