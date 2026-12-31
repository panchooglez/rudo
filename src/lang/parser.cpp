#include "lang/parser.hpp"

#include <algorithm>
#include <map>
#include <utility>
#include <vector>

#include "core/text.hpp"
#include "lang/placeholders.hpp"
#include "lang/refs.hpp"
#include "lang/route_parser.hpp"
#include "lang/syntax.hpp"
#include "lang/type_parser.hpp"
#include "lang/validate.hpp"

namespace rudo {
namespace {

// The fields each kind of step accepts, besides the common ones.
struct StepFields {
    std::vector<std::string_view> required, optional;
    const char* description;  // for "`x` is not used in <description>"
};

const StepFields& fields_of(StepKind kind) {
    static const StepFields llm{{"model", "prompt", "output"},
                                {"ctx", "max_out", "temperature", "fallback_model", "context", "retry", "effects"},
                                "a model step"};
    static const StepFields exec{{"exec", "output"}, {"args", "stdin", "timeout", "retry", "effects"}, "a program step (exec)"};
    static const StepFields flow{{"flow"}, {"input"}, "a step that calls a flow"};
    switch (kind) {
        case StepKind::Exec: return exec;
        case StepKind::Flow: return flow;
        case StepKind::Llm: break;
    }
    return llm;
}

constexpr std::string_view kCommonFields[] = {"check", "over", "on_reject", "next"};

template <class Names>
bool contains(const Names& names, std::string_view name) {
    return std::find(std::begin(names), std::end(names), name) != std::end(names);
}

bool is_known_field(std::string_view name) {
    if (contains(kCommonFields, name)) return true;
    for (const StepKind kind : {StepKind::Llm, StepKind::Exec, StepKind::Flow}) {
        if (contains(fields_of(kind).required, name) || contains(fields_of(kind).optional, name)) return true;
    }
    return false;
}

class FlowParser {
public:
    explicit FlowParser(const std::vector<Token>& tokens) : in_(tokens) {}

    std::vector<Diagnostic>& diagnostics() { return in_.diagnostics; }

    Program parse() {
        Program program;
        if (in_.at_end()) syntax_error(in_.peek(), "the file is empty: it must start with `flow <name>`");
        if (!in_.accept_word("flow")) in_.expected("the file must start with `flow <name>`");
        const Token& name = in_.take_identifier("expected the name of the flow");
        program.name = name.text;
        program.line = name.line;
        program.col = name.col;
        while (in_.peek().kind == Tok::Ident && !in_.cursor.word("step")) flow_field(program);
        if (!in_.cursor.word("step")) in_.expected("expected `step <name>`");
        while (in_.cursor.word("step")) program.steps.push_back(step());
        return program;
    }

private:
    SyntaxReader in_;
    SharedTexts texts_;
    NamedTypes types_;
    // The fields of the current step: where the value of each one starts.
    std::map<std::string, Token> seen_;

    bool has(const std::string& field) const { return seen_.contains(field); }

    // --- before the first step ---

    void flow_field(Program& program) {
        const Token& field = in_.cursor.next();
        if (field.text == "input") return input_format(program);
        if (field.text == "text") return shared_text();
        if (field.text == "type") return named_type();
        syntax_error(field, "field `" + field.text + "` is unknown at flow level (only `input`, `text` and `type`; then come the `step`s)");
    }

    //   input = text | lines | paragraphs | jsonl | csv | exec "program" | { name: type, … }
    void input_format(Program& program) {
        in_.take_symbol("=", "expected '=' after `input`");
        if (in_.cursor.symbol("{")) {
            program.input_fields = read_fields(in_, types_, "input");
            return;
        }
        if (in_.accept_word("exec")) {
            program.input_format = "exec";
            program.input_program = in_.take_name("input = exec", "`input = exec` expects the program name in quotes").text;
            return;
        }
        for (const char* format : {"text", "lines", "paragraphs", "jsonl", "csv"}) {
            if (!in_.accept_word(format)) continue;
            program.input_format = format;
            return;
        }
        in_.expected("`input` must be text (each file is an input), lines, paragraphs, csv (one per row), jsonl (one per line), "
                     "{ topic: string } (a JSON object with those fields) or exec \"program\"");
    }

    // The name in `text <name> =` or `type <name> =`.
    const Token& declared_name(const std::string& kind) {
        const Token& name = in_.take_identifier("expected the name of the " + kind);
        if (is_reserved_word(name.text) || name.text == "input" || !is_identifier(name.text)) {
            in_.error(name, "`" + name.text + "` cannot be the name of a " + kind);
        }
        in_.take_symbol("=", "expected '=' after `" + kind + " " + name.text + "`");
        return name;
    }

    void shared_text() {
        const Token& name = declared_name("text");
        const Token& value = in_.take_text("`text` expects a quoted text (or one in \"\"\" if it spans several lines)");
        if (scan_placeholders(in_, value, {}, "a shared text").any()) {
            in_.error(value, "text `" + name.text + "` cannot contain placeholders: write them in the prompt that uses it");
        }
        // It is used inside a line, so the line break before the closing """ is not part of it.
        const bool ends_in_break = value.kind == Tok::Text && value.text.ends_with('\n');
        if (!texts_.emplace(name.text, value.text.substr(0, value.text.size() - ends_in_break)).second) in_.error(name, "text `" + name.text + "` is repeated");
    }

    void named_type() {
        const Token& name = declared_name("type");
        const OutputField type = read_type(in_, types_);
        if (!types_.emplace(name.text, type).second) in_.error(name, "type `" + name.text + "` is repeated");
    }

    // --- a step ---

    Step step() {
        Step s;
        const Token& keyword = in_.cursor.next();  // `step`
        s.kw_line = keyword.line;
        s.kw_col = keyword.col;
        const Token& name = in_.take_identifier("expected the name of the step");
        s.name = name.text;
        s.line = name.line;
        s.col = name.col;
        seen_.clear();
        while (!in_.at_end() && !in_.cursor.word("step")) step_field(s);
        finish(s);
        return s;
    }

    void step_field(Step& s) {
        const Token& field = in_.take_identifier("expected a field name");
        if (field.text == "flow" && !in_.cursor.symbol("=")) syntax_error(field, "a file has a single `flow`");
        if (!is_known_field(field.text)) {
            syntax_error(field, "field `" + field.text +
                                    "` is unknown (valid fields: model, prompt, output, check, retry, ctx, max_out; also temperature, context, over, "
                                    "effects, fallback_model, on_reject and next; in program steps, exec, args, stdin and timeout; to call "
                                    "another flow, flow and input)");
        }
        in_.take_symbol("=", "expected '=' after `" + field.text + "`");

        const auto [previous, is_new] = seen_.emplace(field.text, in_.peek());
        if (is_new) return field_value(field.text, s);
        in_.error(field, "field `" + field.text + "` is repeated (already defined on line " + std::to_string(previous->second.line) + ")");
        Step discarded;  // it is still read, to move on
        field_value(field.text, discarded);
    }

    void field_value(const std::string& name, Step& s) {
        if (name == "model") {
            s.model = in_.take_name(name, "`model` expects a quoted text").text;
        } else if (name == "fallback_model") {
            s.fallback_model = in_.take_name(name, "`fallback_model` expects a quoted text").text;
        } else if (name == "prompt") {
            s.prompt = in_.take_text("`prompt` expects a quoted text (or one in \"\"\" if it spans several lines)").text;
        } else if (name == "output") {
            s.output = read_fields(in_, types_, "output");
        } else if (name == "check") {
            s.check_line = in_.peek().line;
            s.check_col = in_.peek().col;
            s.check = read_expr(in_.cursor);
        } else if (name == "retry") {
            s.retry = in_.take_integer(name).value_or(0);
        } else if (name == "ctx") {
            s.ctx = positive(name).value_or(kDefaultCtx);
        } else if (name == "max_out") {
            s.max_out = positive(name).value_or(kDefaultMaxOut);
        } else if (name == "temperature") {
            s.temperature = temperature();
        } else if (name == "context") {
            s.context = in_.take_name(name, "`context` expects the name of a context in quotes").text;
        } else if (name == "effects") {
            s.effects = effects();
        } else if (name == "over") {
            over(s);
        } else if (name == "on_reject") {
            on_reject(s);
        } else if (name == "next") {
            s.route = read_route(in_);
        } else if (name == "exec") {
            s.exec = in_.take_name(name, "`exec` expects the name of a program in quotes").text;
        } else if (name == "args") {
            args(s);
        } else if (name == "stdin") {
            template_or_data(s, s.stdin_text, name);
        } else if (name == "timeout") {
            s.timeout_sec = in_.take_integer_between(name, 1, kMaxExecTimeoutSec, "`timeout` (seconds)").value_or(0);
        } else if (name == "flow") {
            const Token& flow = in_.take_name(name, "`flow` expects the name of a flow in quotes");
            s.flow = flow.text;
            if (!is_blank(flow.text) && !is_identifier(flow.text)) {
                in_.error(flow, "`flow` expects the name of a flow of the same folder, without path or extension");
            }
        } else if (name == "input") {
            template_or_data(s, s.flow_input, name);
        }
    }

    std::optional<int> positive(const std::string& field) {
        const Token& at = in_.peek();
        const std::optional<int> n = in_.take_integer(field);
        if (n && *n < 1) {
            in_.error(at, "`" + field + "` must be greater than 0");
            return std::nullopt;
        }
        return n;
    }

    double temperature() {
        if (in_.peek().kind != Tok::Number) in_.expected("`temperature` expects a number between 0 and 2");
        const Token& value = in_.cursor.next();
        if (value.number <= kMaxTemperature) return value.number;
        in_.error(value, "`temperature` must be between 0 and 2 (found " + value.text + ")");
        return 0;
    }

    Effects effects() {
        if (in_.accept_word("pure")) return Effects::Pure;
        if (in_.accept_word("idempotent")) return Effects::Idempotent;
        if (in_.accept_word("once")) return Effects::Once;
        in_.expected("`effects` expects pure, idempotent or once");
    }

    // over = step.list | step | split(input | step.field, bytes, maximum)
    void over(Step& s) {
        s.over_line = in_.peek().line;
        s.over_col = in_.peek().col;
        if (in_.cursor.word("split") && in_.cursor.symbol("(", 1)) {
            in_.cursor.next();
            in_.cursor.next();
            if (in_.peek().kind != Tok::Ident) in_.expected("`split` expects the text to split (`input` or `step.field`)");
            s.over = take_reference(in_.cursor);
            s.split_bytes = split_argument(kMinSplitBytes, kMaxSplitBytes, "the chunk size, in bytes");
            s.split_max = split_argument(1, kMaxListItems, "the maximum number of chunks");
            in_.take_symbol(")", "expected ')' to close `split`");
            return;
        }
        if (in_.peek().kind != Tok::Ident) {
            in_.expected("`over` expects a list from an earlier step (divide.parts), a step with `over`, or split(input, 1500, 32)");
        }
        s.over = take_reference(in_.cursor);
    }

    int split_argument(int low, int high, const std::string& what) {
        in_.take_symbol(",", "`split` needs " + what + ", as in split(input, 1500, 32)");
        return in_.take_integer_between("split", low, high, what + " of `split`").value_or(high);
    }

    void on_reject(Step& s) {
        const Token& at = in_.peek();
        s.on_reject = read_target(in_);
        if (s.on_reject->kind == Target::Kind::End) {
            in_.error(at, "`on_reject = end` makes no sense: a rejected step leaves no output. Use a rescue step or `reject \"reason\"`");
        }
    }

    //   args = "[" [ arg { "," arg } ] "]"        arg = STRING | [ "-" ] NUMBER | REF
    void args(Step& s) {
        in_.take_symbol("[", "`args` expects a list in square brackets, such as [\"--base\", extract.base]");
        if (in_.accept("]")) return;
        do {
            const Token& at = in_.peek();
            if (static_cast<int>(s.args.size()) == kMaxExecArgs) in_.error(at, "too many arguments (maximum " + std::to_string(kMaxExecArgs) + ")");
            s.args.push_back(argument());
        } while (in_.another_item("]"));
    }

    ExecArg argument() {
        const Token& at = in_.peek();
        ExecArg arg;
        arg.line = at.line;
        arg.col = at.col;
        if (at.kind == Tok::Ident && at.text != "true" && at.text != "false") {
            arg.kind = ExecArg::Kind::Ref;
            arg.text = take_reference(in_.cursor);
            return arg;
        }
        if (const std::optional<Token> number = accept_number()) {
            arg.text = number->text;
            return arg;
        }
        if (at.kind != Tok::String) in_.expected("an argument is a quoted text, a number or a `step.field` reference");
        arg.text = in_.cursor.next().text;
        if (arg.text.size() > kMaxExecArgBytes) in_.error(at, "argument too long (maximum " + std::to_string(kMaxExecArgBytes) + " bytes)");
        if (arg.text.find('\0') != std::string::npos) in_.error(at, "an argument cannot contain the null character");
        return arg;
    }

    void template_or_data(Step& s, std::string& text, const std::string& field) {
        if (in_.cursor.symbol("{")) s.data = data(field);
        else text = in_.take_text("`" + field + "` expects a quoted text (or one in \"\"\"), or an object such as { total: extract.total }").text;
    }

    //   "{" item { "," item } "}"      item = name ":" (REF | STRING | NUMBER | true | false) | step.field
    std::vector<DataField> data(const std::string& field) {
        std::vector<DataField> fields;
        in_.cursor.next();  // `{`
        do {
            const DataField one = data_field();
            const bool repeated = std::any_of(fields.begin(), fields.end(), [&](const DataField& f) { return f.name == one.name; });
            if (repeated) in_.error(one.line, one.col, "field `" + one.name + "` is repeated in `" + field + "`");
            else fields.push_back(one);
        } while (in_.another_item("}"));
        return fields;
    }

    DataField data_field() {
        const Token& name = in_.take_identifier("expected `name: value` or `step.field`");
        DataField field;
        field.name = name.text;
        field.line = name.line;
        field.col = name.col;
        if (!in_.accept(":")) {  // `extract.total` is short for `total: extract.total`
            const std::size_t dot = name.text.find('.');
            if (dot == std::string::npos) syntax_error(name, "expected ':' after `" + name.text + "`");
            field.ref = name.text;
            field.name = name.text.substr(dot + 1);
            return field;
        }
        if (!is_identifier(name.text)) in_.error(name, "the name of a field cannot contain dots (`" + name.text + "`)");
        const Token& value = in_.peek();
        if (in_.accept_word("true")) field.literal = true;
        else if (in_.accept_word("false")) field.literal = false;
        else if (const std::optional<Token> number = accept_number()) field.literal = number->number;
        else if (value.kind == Tok::String || value.kind == Tok::Text) field.literal = in_.cursor.next().text;
        else if (value.kind == Tok::Ident) field.ref = take_reference(in_.cursor);
        else in_.expected("the value of `" + name.text + "` must be a reference (`step.field`, input, item), a quoted text, a number, true or false");
        return field;
    }

    // A number, with its sign if it has one; nothing if the next token is something else.
    std::optional<Token> accept_number() {
        const bool negative = in_.cursor.symbol("-");
        if (in_.cursor.peek(negative).kind != Tok::Number) return std::nullopt;
        if (negative) in_.cursor.next();
        Token number = in_.cursor.next();
        if (negative) {
            number.text = "-" + number.text;
            number.number = -number.number;
        }
        return number;
    }

    // --- once the whole step has been read ---

    void finish(Step& s) {
        s.kind = has("exec") ? StepKind::Exec : has("flow") ? StepKind::Flow : StepKind::Llm;
        check_allowed_fields(s);
        read_templates(s);
        if (s.kind == StepKind::Llm && (has("ctx") || has("max_out")) && s.max_out >= s.ctx) {
            in_.error(seen_.at(has("max_out") ? "max_out" : "ctx"), "max_out (" + std::to_string(s.max_out) + ") must be less than ctx (" +
                                                                        std::to_string(s.ctx) + "): the rest of the context is for the prompt");
        }
        // An `enum` and a `bool` already say every valid value: only the other types need a rule.
        const bool needs_check = std::ranges::any_of(s.output, [](const OutputField& f) { return f.type != FieldType::Enum && f.type != FieldType::Bool; });
        if (!s.check && s.kind != StepKind::Flow && needs_check) {
            in_.warning(s.line, s.col, "step `" + s.name + "` has no `check`: its responses will not be verified and errors will slip through unnoticed");
        }
    }

    void check_allowed_fields(const Step& s) {
        const StepFields& allowed = fields_of(s.kind);
        for (const std::string_view field : allowed.required) {
            if (!has(std::string(field))) in_.error(s.line, s.col, "missing field `" + std::string(field) + "` in step `" + s.name + "`");
        }
        for (const auto& [field, value] : seen_) {
            if (contains(allowed.required, field) || contains(allowed.optional, field) || contains(kCommonFields, field)) continue;
            const char* hint = field == "prompt" && s.kind == StepKind::Exec ? ": use `stdin` to pass it data" : "";
            in_.error(s.line, s.col, "`" + field + "` is not used in " + allowed.description + hint + " (step `" + s.name + "`)");
        }
    }

    static bool is_text(const Token& token) { return token.kind == Tok::String || token.kind == Tok::Text; }

    // Checks the placeholders of the prompt, the stdin and the input of a called flow, and puts the shared texts in them.
    // Notes what `data` uses, too.
    void read_templates(Step& s) {
        bool uses_item = false;
        const auto read = [&](const char* field, const char* what, std::string& text) {
            Placeholders found;
            if (!has(field) || !is_text(seen_.at(field))) return found;
            found = scan_placeholders(in_, seen_.at(field), texts_, what);
            uses_item |= found.item;
            s.refs.insert(s.refs.end(), found.refs.begin(), found.refs.end());
            text = expand_shared_texts(text, texts_);
            return found;
        };
        const Placeholders prompt = read("prompt", "the prompt", s.prompt);
        read("stdin", "the stdin", s.stdin_text);
        read("input", "the input of the flow", s.flow_input);
        if (!has("input") && s.has_over()) s.flow_input = "{item}";
        for (const DataField& f : s.data) {
            if (!f.ref.empty() && f.ref != "input") s.refs.push_back({f.ref, f.line, f.col});
        }

        if (has("prompt") && !prompt.any()) {
            in_.error(seen_.at("prompt"), "the prompt does not contain {input}: the input text would never reach the model (in a later step, using {step.field} is enough)");
        }
        if (uses_item && !s.has_over()) in_.error(s.line, s.col, "`{item}` only exists in a step with `over` (step `" + s.name + "`)");
    }
};

// Loads a program and, in turn, the flows it calls.
class Loader {
public:
    explicit Loader(const LoadOptions& options) : options_(options) {}

    LoadedProgram load(std::string_view text) {
        LoadedProgram out;
        const Result<std::vector<Token>> tokens = lex(text);
        if (!tokens) return failed(tokens.error());

        FlowParser parser(*tokens);
        std::optional<Program> program;
        try {
            program = parser.parse();
        } catch (const SyntaxError& e) {
            parser.diagnostics().push_back({e.error.msg, e.error.line, e.error.col, false});
        }
        out.diagnostics = std::move(parser.diagnostics());
        if (program) {
            program->text = std::string(text);
            resolve_models(*program);
            for (Step& s : program->steps) {
                if (s.kind == StepKind::Flow && is_identifier(s.flow)) call(s, out.diagnostics);
            }
            validate_program(*program, out.diagnostics);
        }
        std::stable_sort(out.diagnostics.begin(), out.diagnostics.end(),
                         [](const Diagnostic& a, const Diagnostic& b) { return std::pair(a.line, a.col) < std::pair(b.line, b.col); });
        const bool has_error = std::any_of(out.diagnostics.begin(), out.diagnostics.end(), [](const Diagnostic& d) { return !d.warning; });
        if (program && !has_error) out.program = std::move(program);
        return out;
    }

private:
    const LoadOptions& options_;
    std::vector<std::string> open_;  // the flows being loaded, to detect one that ends up calling itself

    static LoadedProgram failed(const Error& e) {
        LoadedProgram out;
        out.diagnostics.push_back({e.msg, e.line, e.col, false});
        return out;
    }

    void resolve_models(Program& program) const {
        const auto resolve = [&](std::string& model) {
            if (const auto it = options_.models.find(model); it != options_.models.end()) model = it->second;
        };
        for (Step& s : program.steps) {
            resolve(s.model);
            if (s.fallback_model) resolve(*s.fallback_model);
        }
    }

    void call(Step& s, std::vector<Diagnostic>& diagnostics) {
        const auto error = [&](const std::string& msg) { diagnostics.push_back({"flow `" + s.flow + "`: " + msg, s.line, s.col, false}); };
        if (std::find(open_.begin(), open_.end(), s.flow) != open_.end()) {
            return error("it ends up calling itself (" + join(open_, " → ") + " → " + s.flow + "): a program must always terminate");
        }
        const std::optional<std::string> text = options_.read_flow ? options_.read_flow(s.flow) : std::nullopt;
        if (!text) return error("not found (it must be next to this file)");
        open_.push_back(s.flow);
        LoadedProgram called = load(*text);
        open_.pop_back();
        for (const Diagnostic& d : called.diagnostics) {
            if (!d.warning) error("line " + std::to_string(d.line) + ": " + d.msg);
        }
        if (!called.program) return;
        s.called = std::make_shared<Program>(std::move(*called.program));
        s.output = s.called->output;
        // With `over` each field becomes a list, and there are no lists of lists: those of the called flow stay inside it.
        if (s.has_over()) std::erase_if(s.output, [](const OutputField& f) { return f.is_list(); });
        if (s.output.empty()) error("it has no field that every accepted response is sure to have, so there is no output to use");
    }
};

}  // namespace

LoadedProgram load_program(std::string_view text, const LoadOptions& options) { return Loader(options).load(text); }

}  // namespace rudo
