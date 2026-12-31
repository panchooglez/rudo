// program.hpp · the types of a .flow file: steps, routes and the whole program.
//
// A `Program` is a list of steps. Each step is a call to a model or the execution of an
// external program, and leaves a typed output that later steps can use as
// `step.field`. Routes (`next`) only jump forward and the only repetition (`over`) is
// bounded: a program always terminates and its maximum cost is known before running it.
#pragma once

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/json.hpp"
#include "lang/expr_eval.hpp"
#include "lang/lexer.hpp"

namespace rudo {

// The type of a field. A list (`list(T, N)`) says what its items are in `elem` (never another list)
// and how many there can be in `max_items`, so the worst case of a flow is computed on validation.
// An object only exists as the item of a list: `list({ name: string, amount: number }, 10)`.
enum class FieldType { String, Number, Bool, Enum, Object, List };

struct OutputField {
    std::string name;
    FieldType type = FieldType::String;
    std::vector<std::string> options;    // Enum: its values
    std::vector<OutputField> fields;     // Object: its fields, all of them plain values
    FieldType elem = FieldType::String;  // List: the type of its items (`options` and `fields` are theirs)
    int max_items = 0;                   // List
    int line = 0, col = 0;

    bool is_list() const { return type == FieldType::List; }
    OutputField item() const;                          // of a list: one item, without a name
    static OutputField list_of(OutputField item, int max_items);
};

// What both types have in common, or nothing if a value of one cannot be used as the other.
// Two enums give the union of their values.
std::optional<OutputField> common_type(const OutputField& a, const OutputField& b);

// Is every value of `from` a valid value of `to`? An enum is also a text, but a text is not an enum.
bool fits(const OutputField& from, const OutputField& to);

// How to name a type in a message: "a number", "a list"…
const char* type_name(FieldType t);

// A type as it is written in a flow: `enum("a", "b")`, `list({ name: string }, 8)`; and a list of fields.
std::string to_flow(const OutputField& type);
std::string to_flow(const std::vector<OutputField>& fields);

inline constexpr int kDefaultCtx = 4096;
inline constexpr int kDefaultMaxOut = 512;
inline constexpr double kMaxTemperature = 2.0;

// --- Language limits (decided here; see docs/language.md) ---
inline constexpr int kMaxSteps = 32;            // steps per file
inline constexpr int kMaxCallsPerInput = 256; // worst case of calls (models + processes) per input
inline constexpr int kMaxListItems = 64;        // items of a list (`list(T, N)`, N <= 64)
inline constexpr int kMinSplitBytes = 200;      // chunk size of `split`
inline constexpr int kMaxSplitBytes = 32000;
inline constexpr int kMaxExecArgs = 32;
inline constexpr std::size_t kMaxExecArgBytes = 4096;
inline constexpr int kDefaultExecTimeoutSec = 30;
inline constexpr int kMaxExecTimeoutSec = 1800;

enum class StepKind { Llm, Exec, Flow };

// What happens if a step is repeated after an interruption (docs/projects.md).
enum class Effects { Unset, Pure, Idempotent, Once };

// Where execution goes after a step.
struct Target {
    enum class Kind { Step, End, Reject } kind = Kind::End;
    std::string name;    // Step: the name of the target step
    std::string reason;  // Reject: the reason that is recorded
    int line = 0, col = 0;
};

struct MatchArm {
    std::string key;     // a value of the enum, or true / false
    Target target;
    int line = 0, col = 0;
};

struct WhenArm {
    ExprPtr cond;
    Target target;
    int line = 0, col = 0;
};

// `next`: without it, the following step in file order (or the end after the last one).
struct Route {
    enum class Kind { Sequence, Goto, Match, When } kind = Kind::Sequence;
    Target target;                 // Goto
    std::string ref;               // Match: the field it decides on
    int line = 0, col = 0;
    std::vector<MatchArm> arms;    // Match
    std::vector<WhenArm> whens;    // When
    std::optional<Target> otherwise;  // else (required in When; in Match, if the enum is not fully covered)
};

// An argument of a program: a literal text or a reference to the output of a step.
struct ExecArg {
    enum class Kind { Literal, Ref } kind = Kind::Literal;
    std::string text;
    int line = 0, col = 0;
};

// A field of a JSON object that a step sends to a program or to another flow: a reference or a literal.
struct DataField {
    std::string name;
    std::string ref;  // `input`, `item`, `step.field`…; empty if it is a literal
    Json literal;
    int line = 0, col = 0;
};

// A reference to a value outside the step: a {step.field} placeholder, or a field of `data`.
struct PromptRef {
    std::string name;
    int line = 0, col = 0;
};

struct Program;

struct Step {
    std::string name;
    int line = 0, col = 0;          // the name of the step
    int kw_line = 0, kw_col = 0;    // the word `step`

    StepKind kind = StepKind::Llm;

    // Model steps.
    std::string model;
    std::string prompt;                // with {input}, {step.field}, {{ and }} unresolved (see template.hpp)
    int ctx = kDefaultCtx;
    int max_out = kDefaultMaxOut;
    double temperature = 0;            // 0 = always the same response; the higher, the more varied
    std::optional<std::string> fallback_model;
    std::string context;               // name in `contexts` of rudo.json
    std::string context_text;          // what was read from its folder; prepended to the prompt

    // Program steps.
    std::string exec;                  // name in `programs` of rudo.json
    std::string exec_sha256;           // the fingerprint of that program; empty until a run prepares it
    std::vector<ExecArg> args;
    std::string stdin_text;            // template; empty = no input
    int timeout_sec = 0;               // 0 = that of rudo.json

    // Flow steps: another flow is called with one input and its response is the output of the step.
    std::string flow;                  // name of the flow, in the same folder
    std::string flow_input = "{input}";  // template; {item} by default in a step with `over`
    std::shared_ptr<Program> called;   // that flow, already validated

    // `stdin = { … }` or `input = { … }`: a JSON object instead of a template. Empty if it is a template.
    std::vector<DataField> data;

    // Common.
    std::vector<OutputField> output;   // in a flow step, what the called flow always gives
    ExprPtr check;                     // null if the step has no `check`
    int check_line = 0, check_col = 0;
    int retry = 0;
    Effects effects = Effects::Unset;
    std::optional<Target> on_reject;   // where to go if the step is rejected after using up its retries
    Route route;
    std::vector<PromptRef> refs;       // what the templates and `data` use from outside the step

    // `over = step.list`, `over = step` (the items of another step with `over`) or
    // `over = split(text, bytes, maximum)`: the step runs once per item, with {item}. Its `output`
    // describes ONE item; later steps see lists (`published`).
    std::string over;                    // the list, the step, or the text to split (`input` or `step.field`)
    int split_bytes = 0, split_max = 0;  // > 0 if `over` splits a text
    int over_line = 0, over_col = 0;
    std::vector<OutputField> published;  // computed on validation; only with `over`

    bool has_over() const { return !over.empty(); }

    // What the other steps see of this step's output.
    const std::vector<OutputField>& visible_output() const { return has_over() ? published : output; }
};

// A complete .flow file.
struct Program {
    std::string name;
    std::string text;                   // the file, as it was read
    std::string input_format = "text";  // how each input file is divided (runtime/formats.hpp)
    std::string input_program;          // input = exec "name"
    std::vector<OutputField> input_fields;  // input = { … }: each input is a JSON object with these fields
    int line = 0, col = 0;
    std::vector<Step> steps;

    // Computed on validation (validate.hpp).
    int worst_llm_calls = 0;           // worst path: model calls (with retries and fallback)
    int worst_exec_calls = 0;          // worst path: launched processes. It may be another path
    int worst_calls = 0;               // worst path: both together
    std::vector<OutputField> output;   // the fields of every accepted response, whatever the path

    const Step& step(int i) const { return steps[static_cast<std::size_t>(i)]; }
    Step& step(int i) { return steps[static_cast<std::size_t>(i)]; }
    int step_count() const { return static_cast<int>(steps.size()); }
    int index_of(std::string_view step_name) const;  // -1 if there is none
    bool takes_fields() const { return !input_fields.empty(); }
};

// Calls `visit` with every step of the program and of the flows it calls.
void for_each_step(const Program& program, const std::function<void(const Step&)>& visit);
void for_each_step(Program& program, const std::function<void(Step&)>& visit);

// Everything the results of a flow depend on besides its input: its text, its models, its contexts, its
// programs and the flows it calls. If it changes, what was already done is done again.
enum class ProgramFiles { Count, Ignore };  // Ignore: as if the files of its programs never changed
std::string program_identity(const Program& program, ProgramFiles files = ProgramFiles::Count);
// The same for one step.
std::string step_identity(const Step& step, ProgramFiles files = ProgramFiles::Count);

// Names for models: from rudo.json (`"models": {"small": "qwen3:4b-instruct"}`) or from `--model`.
using ModelAliases = std::map<std::string, std::string>;

struct Diagnostic {
    std::string msg;
    int line = 0, col = 0;
    bool warning = false;
};

struct LoadedProgram {
    std::optional<Program> program;
    std::vector<Diagnostic> diagnostics;

    bool ok() const { return program.has_value(); }
};

// The type of a field in an expression (an enum behaves like a text). Empty for an object.
std::optional<ExprType> expr_type_of(const OutputField& f);

}  // namespace rudo
