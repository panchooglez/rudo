#include "cli/screen.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <format>

#include "core/text.hpp"

namespace rudo::cli {
namespace {

// A value in one line: texts without quotes, and long ones cut.
std::string value_text(const Json& value) {
    constexpr std::size_t kMaxValueWidth = 48;
    std::string text;
    if (const Json::Array* items = as_array(&value); items && std::all_of(items->begin(), items->end(), [](const Json& j) { return as_string(&j); })) {
        std::vector<std::string> texts;
        for (const Json& item : *items) texts.push_back(*as_string(&item));
        text = "[" + join(texts) + "]";
    } else {
        text = as_string(&value) ? *as_string(&value) : dump(value);
    }
    std::replace_if(text.begin(), text.end(), [](char c) { return c == '\n' || c == '\r' || c == '\t'; }, ' ');
    return fit(text, kMaxValueWidth);
}

// A value that would be right for a field, to show what an input looks like.
Json sample(const OutputField& type) {
    switch (type.type) {
        case FieldType::String: return "…";
        case FieldType::Number: return 1;
        case FieldType::Bool: return true;
        case FieldType::Enum: return type.options.front();
        case FieldType::List: return Json::Array{sample(type.item())};
        case FieldType::Object: break;
    }
    Json::Object object;
    for (const OutputField& f : type.fields) object.emplace_back(f.name, sample(f));
    return object;
}

}  // namespace

const Terminal& screen() {
    static const Terminal terminal = terminal_of(1);
    return terminal;
}

const Style& style() {
    static const Style style{screen().color};
    return style;
}

void print(std::string_view line) {
    std::fwrite(line.data(), 1, line.size(), stdout);
    std::fputc('\n', stdout);
    std::fflush(stdout);
}

std::string percent(double ratio) { return std::format("{:.1f} %", ratio * 100.0); }

std::string bar(double ratio) {
    constexpr int kCells = 20;
    const int full = static_cast<int>(std::lround(std::clamp(ratio, 0.0, 1.0) * kCells));
    std::string cells;
    for (int i = 0; i < kCells; ++i) cells += i < full ? "█" : "░";
    return cells;
}

std::string shown(const fs::path& path) {
    std::error_code ec;
    const fs::path relative = path.is_absolute() ? path.lexically_relative(fs::current_path(ec)) : path;
    return to_utf8(relative.empty() || *relative.begin() == ".." ? path : relative);
}

std::string response_line(const Json& response, std::size_t width) {
    const Json::Object* fields = std::get_if<Json::Object>(&response.v);
    if (!fields) return fit(value_text(response), width);
    std::string line;
    std::size_t used = 0;
    for (const auto& [name, value] : *fields) {
        const std::string text = value_text(value), separator = line.empty() ? "" : " · ";
        const std::size_t needed = display_width(separator) + display_width(name) + 2 + display_width(text);
        if (used + needed > width) {
            const std::size_t fixed = display_width(separator) + display_width(name) + 2;
            constexpr std::size_t kUseful = 6;  // fewer characters of a value say nothing
            if (used + fixed + kUseful <= width) return line + style().dim(separator + name + ": ") + fit(text, width - used - fixed);
            return line + (used + 2 <= width ? style().dim(" …") : "");
        }
        line += style().dim(separator + name + ": ") + text;
        used += needed;
    }
    return line;
}

InputHelp input_help(const std::string& flow_name, const Program& program, const fs::path& samples) {
    const std::string run = "rudo run " + flow_name + " ";
    std::error_code ec;
    const bool has_samples = !samples.empty() && fs::is_directory(samples, ec) && !fs::is_empty(samples, ec);
    const auto example = [&](const std::string& file) { return run + (has_samples ? shown(samples) + "/" : file); };
    if (program.takes_fields()) {
        OutputField object;
        object.type = FieldType::Object;
        object.fields = program.input_fields;
        return {"a JSON object " + to_flow(program.input_fields), run + "<file.json>      with " + dump(sample(object)) + " inside"};
    }
    const std::string& format = program.input_format;
    if (format == "lines") return {"a line of a file", example("<file>")};
    if (format == "paragraphs") return {"a paragraph of a file (blank lines separate them)", example("<file>")};
    if (format == "csv") return {"a row of a CSV (its first row names the columns)", example("<file.csv>")};
    if (format == "jsonl") return {"a line of a JSONL file", example("<file.jsonl>")};
    if (format == "exec") return {"whatever the program `" + program.input_program + "` returns from a file", example("<file>")};
    return {"a whole file", example("<file or folder>")};
}

}  // namespace rudo::cli
