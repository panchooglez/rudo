#include "runtime/explain.hpp"

#include <algorithm>
#include <optional>
#include <vector>

#include "core/jsonl.hpp"
#include "core/text.hpp"

namespace rudo {
namespace {

std::string indented(const std::string& text, const std::string& margin) {
    std::string out = margin;
    for (const char c : text) {
        out += c;
        if (c == '\n') out += margin;
    }
    return out;
}

std::string field(const Json& line, std::string_view key) { return string_or(line, key, "?"); }

// The name of a step as seen from input `id`: "extract", or "classify/read" for a step of a flow it
// called. Empty if the line belongs to another input.
std::string step_of(const Json& line, const std::string& id) {
    const std::string doc = field(line, "doc"), step = field(line, "step");
    if (doc == id) return step;
    return doc.starts_with(id + "/") ? doc.substr(id.size() + 1) + "/" + step : std::string();
}

// The last line of each step, in the order they finished.
class StepLines {
public:
    void add(const std::string& name, const Json& line) {
        const auto it = std::find_if(lines_.begin(), lines_.end(), [&](const auto& l) { return l.first == name; });
        if (it == lines_.end()) lines_.emplace_back(name, line);
        else it->second = line;
    }
    const std::vector<std::pair<std::string, Json>>& all() const { return lines_; }

private:
    std::vector<std::pair<std::string, Json>> lines_;
};

// The fields of an object, one per line and aligned; any other value, as JSON.
std::string fields_of(const Json& value, const std::string& margin, const Style& style) {
    const Json::Object* fields = std::get_if<Json::Object>(&value.v);
    if (!fields) return margin + dump(value) + "\n";
    std::size_t width = 0;
    for (const auto& [name, member] : *fields) width = std::max(width, display_width(name));
    std::string out;
    for (const auto& [name, member] : *fields) {
        const std::string* text = as_string(&member);
        std::string shown = text ? *text : dump(member);
        const std::string next_line = "\n" + margin + std::string(width + 2, ' ');
        for (std::size_t at = 0; (at = shown.find('\n', at)) != std::string::npos; at += next_line.size()) shown.replace(at, 1, next_line);
        out += margin + style.dim(pad_right(name, width)) + "  " + shown + "\n";
    }
    return out;
}

std::string status_mark(bool accepted, const Style& style) { return accepted ? style.green(kGood) : style.red(kBad); }

std::string describe_input(const std::string& id, const Json& line, const Style& style) {
    const bool accepted = field(line, "status") == "accepted";
    std::string out = status_mark(accepted, style) + " " + style.bold(id) + "  " + (accepted ? style.green("accepted") : style.red("rejected")) + "\n";
    std::vector<std::string> path;
    if (const Json::Array* steps = as_array(get(line, "steps"))) {
        for (const Json& step : *steps) path.push_back(field(step, "step"));
    }
    if (!path.empty()) out += "  " + style.dim("path    ") + join(path, " → ") + "\n";
    if (const std::string* reason = as_string(get(line, "reason"))) out += "  " + style.dim("reason  ") + *reason + "\n";
    if (const Json* response = get(line, "response"); response && accepted) out += "\n" + style.bold("Result") + "\n" + fields_of(*response, "  ", style);
    return out;
}

std::string describe_step(const std::string& name, const Json& line, const Style& style) {
    const std::string status = field(line, "status");
    std::string details = status;
    if (get(line, "attempts")) details += " · " + counted(int_or(line, "attempts", 0), "attempt", "attempts");
    if (const std::string* model = as_string(get(line, "model"))) details += " · " + *model;
    if (bool_or(line, "fallback", false)) details += " (fallback model)";
    std::string out = "\n" + status_mark(status == "accepted", style) + " " + style.dim("step ") + style.bold(name) + "  " + style.dim(details) + "\n";
    if (const std::string* reason = as_string(get(line, "reason"))) out += "    " + *reason + "\n";
    if (const Json* output = get(line, "output")) out += fields_of(*output, "    ", style);
    return out;
}

std::string describe_call(const std::string& step, const Json& line, const Style& style) {
    const std::string kind = field(line, "kind"), result = field(line, "result");
    const bool valid = result == "ok";
    std::string out = "\n" + status_mark(valid, style) + " " + style.bold(step + " #" + std::to_string(int_or(line, "call", 0))) + "  " +
                      style.dim(kind + " " + field(line, kind == "model" ? "model" : "program") + (valid ? " · valid" : " · not valid")) + "\n";
    const std::string margin = "    " + style.dim("│") + " ";
    out += "  " + style.dim("input") + "\n" + indented(field(line, "input"), margin) + "\n";
    out += "  " + style.dim("output") + "\n" + indented(field(line, "output"), margin) + "\n";
    if (const std::string* detail = as_string(get(line, "detail"))) out += "  " + style.dim("detail  ") + *detail + "\n";
    if (!valid) out += "  " + style.dim("why it was not valid  ") + style.red(result) + "\n";
    return out;
}

}  // namespace

std::string explain_input(std::string_view output_contents, std::string_view trace_contents, const std::string& id, const Style& style) {
    std::optional<Json> input;  // the final line of the input (the last one wins)
    StepLines steps;
    for_each_json_line(output_contents, [&](const Json& line) {
        if (const std::string* line_id = as_string(get(line, "id"))) {
            if (*line_id == id) input = line;
        } else if (const std::string step = step_of(line, id); !step.empty()) {
            steps.add(step, line);
        }
    });
    if (!input && steps.all().empty()) return {};

    std::string out = input ? describe_input(id, *input, style)
                            : style.yellow(kWarn) + " " + style.bold(id) + "  unfinished: some steps are done, but not the last one\n";
    for (const auto& [name, line] : steps.all()) out += describe_step(name, line, style);

    if (trace_contents.empty()) return out;
    std::string calls;
    for_each_json_line(trace_contents, [&](const Json& line) {
        if (const std::string step = step_of(line, id); !step.empty()) calls += describe_call(step, line, style);
    });
    return out + (calls.empty() ? "\n(the trace has no calls for this input)\n" : "\n" + style.bold("Calls, from the trace") + "\n" + calls);
}

}  // namespace rudo
