// cmd_compare.cpp · `rudo compare <measurements.jsonl> <A> <B>`: is one flow better than another?
#include <string>

#include "cli/args.hpp"
#include "cli/commands.hpp"
#include "cli/exit_codes.hpp"
#include "cli/reports.hpp"
#include "cli/screen.hpp"
#include "cli/usage.hpp"
#include "core/paths.hpp"
#include "core/text.hpp"
#include "eval/comparison.hpp"

namespace rudo::cli {
int cmd_compare(int argc, char** argv) {
    const Result<Args> args = Args::parse(argc, argv, {.min_positional = 3, .max_positional = 3});
    if (!args) return usage(argv[1], args.error());
    const std::string path = args->at(0), name_a = args->at(1), name_b = args->at(2);
    const auto text = read_file(from_utf8(path));
    if (!text) return report({"Cannot open `" + path + "`."});
    const auto a = last_measurement(*text, name_a);
    const auto b = last_measurement(*text, name_b);
    if (!a || !b) return report({"There is no complete measurement of `" + (a ? name_b : name_a) + "` in " + path + "."});
    const Result<Comparison> comparison = compare_measurements(*a, *b);
    if (!comparison) return report(comparison.error());

    print(style().bold("The same " + counted(comparison->cases, "case", "cases") + " in both measurements") + "\n");
    print_measurements(name_a, *a, name_b, *b);
    print_comparison(*comparison);
    print(style().dim("Each comparison is tested on its own: if you make several, demand a lower p."));
    return kExitOk;
}

}  // namespace rudo::cli
