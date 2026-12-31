#include "cli/test_args.hpp"

#include <charconv>
#include <map>

namespace rudo::cli {
namespace {

Result<double> read_ratio(const std::string& text) {
    double ratio = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), ratio);
    if (error != std::errc() || end != text.data() + text.size() || !(ratio >= 0 && ratio <= 1)) {
        return fail("--min-acc must be a number between 0 and 1 (for example 0.90), not `" + text + "`.");
    }
    return ratio;
}

Result<void> read_models(const std::vector<std::string>& overrides, TestArgs& test) {
    std::map<std::string, std::vector<std::string>> by_name;
    for (const std::string& text : overrides) {
        const auto model = read_model_override(text);
        if (!model) return std::unexpected(model.error());
        by_name[model->first].push_back(model->second);
    }
    for (auto& [name, models] : by_name) {
        if (models.size() == 1) {
            test.options.models[name] = models[0];
        } else if (test.compares()) {
            return fail("--model can give several models to one name only, not to `" + test.compared_name + "` and `" + name + "`.");
        } else {
            test.compared_name = name;
            test.compared_models = std::move(models);
        }
    }
    return {};
}

}  // namespace

Args::Spec test_spec() {
    return with_common_options({.flags = {"--record", "--replay"}, .options = {"--min-acc", "--out"}, .max_positional = 2});
}

Result<TestArgs> parse_test_args(const Args& args) {
    Result<Options> options = read_options(args);
    if (!options) return std::unexpected(options.error());
    TestArgs test;
    test.flow = args.at(0);
    test.cases = args.at(1);
    test.out = args.value("--out");
    test.record = args.has("--record");
    test.replay = args.has("--replay");
    test.options = std::move(*options);
    if (args.has("--min-acc")) {
        const Result<double> ratio = read_ratio(args.value("--min-acc"));
        if (!ratio) return std::unexpected(ratio.error());
        test.min_accuracy = *ratio;
    }
    if (const Result<void> models = read_models(args.values("--model"), test); !models) return std::unexpected(models.error());

    if (test.record && test.replay) return fail("--record and --replay cannot go together.");
    if (test.record && !test.options.trace_file.empty()) return fail("--record already writes a trace: use it without --trace.");
    if (test.replay && args.has("--engine")) return fail("--replay is already an engine: use it without --engine.");
    if ((test.record || test.replay) && test.compares()) return fail("--record and --replay work with one model, not comparing several.");
    if (test.whole_project() && !test.options.trace_file.empty()) return fail("--trace needs a flow: each one would overwrite the trace of the previous one.");
    return test;
}

}  // namespace rudo::cli
