#include "runtime/formats.hpp"

#include <algorithm>

#include "core/json.hpp"
#include "core/text.hpp"
#include "project/programs.hpp"
#include "runtime/exec.hpp"

namespace rudo {
namespace {

std::unexpected<Error> format_error(const std::string& id, const std::string& msg) { return fail("`" + id + "`: " + msg); }

// Collects the inputs of a file. One without an id of its own is called "<file>#<position>".
class InputList {
public:
    explicit InputList(const std::string& file) : file_(file) {}

    void add(std::string text, std::string id = {}) {
        if (id.empty()) id = file_ + "#" + std::to_string(inputs_.size() + 1);
        inputs_.push_back({std::move(id), std::move(text)});
        any_right_ = true;
    }
    // A part of the file that cannot be read. It keeps its position, so correcting it does not rename the others.
    void add_wrong(std::string text, std::string problem) {
        if (first_problem_.empty()) first_problem_ = problem;
        inputs_.push_back({file_ + "#" + std::to_string(inputs_.size() + 1), std::move(text), std::move(problem)});
    }
    Result<std::vector<Input>> take() {
        if (!any_right_ && !first_problem_.empty()) return format_error(file_, first_problem_);
        return std::move(inputs_);
    }

private:
    const std::string& file_;
    std::vector<Input> inputs_;
    std::string first_problem_;
    bool any_right_ = false;
};

Result<std::vector<Input>> inputs_from_lines(const Input& file) {
    InputList inputs(file.id);
    for (const std::string_view line : split_lines(file.text)) {
        if (!is_blank(line)) inputs.add(std::string(line));
    }
    return inputs.take();
}

Result<std::vector<Input>> inputs_from_paragraphs(const Input& file) {
    InputList inputs(file.id);
    std::string paragraph;
    const auto close = [&] {
        if (!paragraph.empty()) inputs.add(std::exchange(paragraph, {}));
    };
    for (const std::string_view line : split_lines(file.text)) {
        if (is_blank(line)) {
            close();
        } else {
            if (!paragraph.empty()) paragraph += '\n';
            paragraph += line;
        }
    }
    close();
    return inputs.take();
}

// One input per line: its `id` and its `text`, if they are there; otherwise, the whole line is the text.
Result<std::vector<Input>> inputs_from_jsonl(const Input& file) {
    InputList inputs(file.id);
    int number = 0;
    for (const std::string_view line : split_lines(file.text)) {
        ++number;
        if (is_blank(line)) continue;
        const Result<Json> json = parse(line);
        if (json) inputs.add(string_or(*json, "text", line), string_or(*json, "id", ""));
        else inputs.add_wrong(std::string(line), "line " + std::to_string(number) + " is not JSON: " + json.error().msg);
    }
    return inputs.take();
}

// An object of a flow with `input = { … }`, without its `id` if that is not one of the fields.
void add_object(InputList& inputs, Json json, bool id_is_a_field, const std::string& default_id) {
    std::string id = default_id;
    if (auto* object = std::get_if<Json::Object>(&json.v); object && !id_is_a_field) {
        id = string_or(json, "id", default_id);
        std::erase_if(*object, [](const auto& member) { return member.first == "id"; });
    }
    inputs.add(dump(json), id);
}

using CsvRow = std::vector<std::string>;

bool is_empty(const CsvRow& row) { return row.size() == 1 && row[0].empty(); }

// The separator of a CSV is the one its header uses most: a comma, a semicolon (what spreadsheets write
// where the decimal mark is a comma) or a tab.
char csv_separator(std::string_view text) {
    char best = ',';
    std::ptrdiff_t most = 0;
    std::string header;
    bool quoted = false;
    for (const char c : text) {
        if (c == '"') quoted = !quoted;
        else if (c == '\n' && !quoted) break;
        else if (!quoted) header += c;
    }
    for (const char candidate : {',', ';', '\t'}) {
        const std::ptrdiff_t times = std::count(header.begin(), header.end(), candidate);
        if (times > most) {
            best = candidate;
            most = times;
        }
    }
    return best;
}

// The rows of a CSV (RFC 4180): separators and line breaks inside quotes are text, and `""` is a quote.
Result<std::vector<CsvRow>> parse_csv(std::string_view text) {
    const char separator = csv_separator(text);
    std::vector<CsvRow> rows{CsvRow(1)};
    bool quoted = false;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        std::string& cell = rows.back().back();
        if (quoted) {
            if (c != '"') cell += c;
            else if (i + 1 < text.size() && text[i + 1] == '"') cell += text[++i];
            else quoted = false;
        } else if (c == '"' && cell.empty()) {
            quoted = true;
        } else if (c == separator) {
            rows.back().emplace_back();
        } else if (c == '\n') {
            rows.emplace_back(1);
        } else if (c != '\r') {
            cell += c;
        }
    }
    if (quoted) return fail("there is an unclosed quote");
    return rows;
}

// Each row after the header reaches the model as "column: value" lines.
Result<std::vector<Input>> inputs_from_csv(const Input& file) {
    const Result<std::vector<CsvRow>> rows = parse_csv(file.text);
    if (!rows) return format_error(file.id, rows.error().msg);
    const CsvRow& header = rows->front();
    InputList inputs(file.id);
    for (std::size_t r = 1; r < rows->size(); ++r) {
        const CsvRow& row = (*rows)[r];
        if (is_empty(row)) continue;
        if (row.size() != header.size()) {
            inputs.add_wrong(join(row), "row " + std::to_string(r + 1) + " has " + std::to_string(row.size()) + " columns and the header " +
                                            std::to_string(header.size()));
            continue;
        }
        std::string id, text;
        for (std::size_t c = 0; c < header.size(); ++c) {
            if (header[c] == "id") id = row[c];
            text += header[c] + ": " + row[c] + "\n";
        }
        inputs.add(std::move(text), std::move(id));
    }
    return inputs.take();
}

// The answer of an input program: {"inputs": ["text", {"id": "x", "text": "…"}]}.
Result<std::vector<Input>> inputs_from_answer(const std::string& file, const std::string& program, const std::string& answer) {
    const Result<Json> json = parse(answer);
    const Json::Array* items = json ? as_array(get(*json, "inputs")) : nullptr;
    if (!items) return format_error(file, "`" + program + "` must answer {\"inputs\": [...]}");
    InputList inputs(file);
    for (const Json& item : *items) {
        const std::string* text = as_string(&item) ? as_string(&item) : as_string(get(item, "text"));
        if (!text) return format_error(file, "each input of `" + program + "` is a text or {\"id\", \"text\"}");
        inputs.add(*text, string_or(item, "id", ""));
    }
    return inputs.take();
}

}  // namespace

Splitter splitter_for(std::string_view format) {
    if (format == "lines") return inputs_from_lines;
    if (format == "paragraphs") return inputs_from_paragraphs;
    if (format == "jsonl") return inputs_from_jsonl;
    if (format == "csv") return inputs_from_csv;
    return {};
}

Splitter object_splitter(const std::vector<OutputField>& fields) {
    const bool id_is_a_field = std::any_of(fields.begin(), fields.end(), [](const OutputField& f) { return f.name == "id"; });
    return [id_is_a_field](const Input& file) -> Result<std::vector<Input>> {
        InputList inputs(file.id);
        if (Result<Json> whole = parse(file.text)) {
            add_object(inputs, std::move(*whole), id_is_a_field, file.id);
            return inputs.take();
        }
        int number = 0;
        for (const std::string_view line : split_lines(file.text)) {
            ++number;
            if (is_blank(line)) continue;
            if (Result<Json> json = parse(line)) add_object(inputs, std::move(*json), id_is_a_field, "");
            else inputs.add_wrong(std::string(line), "line " + std::to_string(number) + " is not JSON (" + json.error().msg + "). This flow takes a JSON object, or one per line");
        }
        return inputs.take();
    };
}

Splitter program_splitter(const AllowedProgram& program, ProcessRunner& runner) {
    return [&program, &runner](const Input& file) -> Result<std::vector<Input>> {
        if (const auto bad = verify_program(program)) return format_error(file.id, *bad);
        const ScratchDir work;
        if (!work.ok()) return format_error(file.id, "could not create a working folder");
        ProcessSpec spec = spec_for(program, {});
        spec.stdin_data = file.text;
        spec.cwd = to_utf8(work.path());
        const Result<ProcessResult> result = runner.run(spec);
        if (!result) return std::unexpected(result.error());
        if (result->end != ProcessResult::End::Exited || result->exit_code != 0) {
            return format_error(file.id, "input program `" + program.name + "` failed: " + clip(result->err, 300));
        }
        return inputs_from_answer(file.id, program.name, result->out);
    };
}

Result<std::optional<Input>> TextSource::next() {
    Result<std::optional<Input>> file = files_->next();
    if (!file || !*file) return file;
    std::string& text = (*file)->text;
    text = std::string(without_bom(text));
    if (const std::size_t bad = find_invalid_utf8(text); bad != std::string::npos) {
        const auto line = 1 + std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(bad), '\n');
        (*file)->problem = "it is not a UTF-8 text (line " + std::to_string(line) + "). Save it again as UTF-8";
    }
    return file;
}

Result<std::optional<Input>> SplitSource::next() {
    while (pending_.empty()) {
        const Result<std::optional<Input>> file = files_->next();
        if (!file || !*file) return file;
        if (!(*file)->problem.empty()) return format_error((*file)->id, (*file)->problem);
        Result<std::vector<Input>> parts = split_(**file);
        if (!parts) return std::unexpected(parts.error());
        for (Input& part : *parts) {
            if (!seen_.insert(part.id).second) return format_error((*file)->id, "id `" + part.id + "` is repeated");
            pending_.push_back(std::move(part));
        }
    }
    Input input = std::move(pending_.front());
    pending_.pop_front();
    return std::optional(std::move(input));
}

}  // namespace rudo
