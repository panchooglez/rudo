#include "lang/validate.hpp"

#include <algorithm>
#include <map>
#include <set>

#include "core/text.hpp"
#include "lang/refs.hpp"
#include "lang/schema.hpp"

namespace rudo {
namespace {

std::vector<std::string> names_of(const std::vector<OutputField>& fields) {
    std::vector<std::string> names;
    for (const OutputField& f : fields) names.push_back(f.name);
    return names;
}

const OutputField* find_field(const std::vector<OutputField>& fields, std::string_view name) {
    const auto it = std::find_if(fields.begin(), fields.end(), [&](const OutputField& f) { return f.name == name; });
    return it == fields.end() ? nullptr : &*it;
}

bool is_reserved_step_name(std::string_view name) {
    return name == "input" || name == "item" || name == "end" || name == "reject" || name == "step" || name == "flow";
}

class Validator {
public:
    Validator(Program& program, std::vector<Diagnostic>& diagnostics) : p_(program), diagnostics_(diagnostics) {}

    void run() {
        if (p_.steps.empty()) return;
        if (p_.step_count() > kMaxSteps) {
            return error(p_.line, p_.col, "the file has " + std::to_string(p_.step_count()) + " steps and the maximum is " + std::to_string(kMaxSteps));
        }
        check_names();
        find_edges();
        find_reachable();
        for (int i = 0; i < p_.step_count(); ++i) resolve_over(i);  // before the rest: it decides what later steps see
        for (int i = 0; i < p_.step_count(); ++i) check_step(i);
        find_certain_output();
        check_budget();
    }

private:
    // Where a step can go. Leaving through a rejection, the step has no output.
    struct Edge {
        enum class To { Step, End } to = To::Step;
        int step = -1;
        bool rejected = false;
    };
    // What a step with `over` goes through.
    struct Items {
        OutputField type;
        int maximum = 0;
    };

    Program& p_;
    std::vector<Diagnostic>& diagnostics_;
    std::vector<std::vector<Edge>> edges_;  // by step
    std::vector<bool> reachable_;
    std::map<int, Items> items_;            // of the steps with a correct `over`

    void error(int line, int col, std::string msg) { diagnostics_.push_back({std::move(msg), line, col, false}); }
    const std::vector<Edge>& edges(int i) const { return edges_[static_cast<std::size_t>(i)]; }
    bool reachable(int i) const { return reachable_[static_cast<std::size_t>(i)]; }

    void check_names() {
        std::map<std::string, int> defined;  // name → line
        for (const Step& s : p_.steps) {
            if (is_reserved_step_name(s.name)) error(s.line, s.col, "`" + s.name + "` is a reserved word and cannot be the name of a step");
            if (s.name.find('.') != std::string::npos) error(s.line, s.col, "the name of a step cannot contain dots (`" + s.name + "`)");
            const auto [previous, is_new] = defined.emplace(s.name, s.line);
            if (!is_new) {
                error(s.line, s.col, "step `" + s.name + "` is repeated (already defined on line " + std::to_string(previous->second) + ")");
            }
        }
    }

    // --- the graph ---

    void find_edges() {
        for (int i = 0; i < p_.step_count(); ++i) {
            const Step& s = p_.step(i);
            edges_.emplace_back();
            switch (s.route.kind) {
                case Route::Kind::Sequence:
                    if (i + 1 < p_.step_count()) edges_.back().push_back({Edge::To::Step, i + 1});
                    else edges_.back().push_back({Edge::To::End});
                    break;
                case Route::Kind::Goto: add_edge(i, s.route.target, "next"); break;
                case Route::Kind::Match:
                    for (const MatchArm& arm : s.route.arms) add_edge(i, arm.target, "next");
                    break;
                case Route::Kind::When:
                    for (const WhenArm& arm : s.route.whens) add_edge(i, arm.target, "next");
                    break;
            }
            if (s.route.otherwise) add_edge(i, *s.route.otherwise, "next");
            if (s.on_reject) add_edge(i, *s.on_reject, "on_reject");
        }
    }

    void add_edge(int from, const Target& target, const std::string& field) {
        std::vector<Edge>& out = edges_[static_cast<std::size_t>(from)];
        const bool rejected = field == "on_reject";
        if (target.kind == Target::Kind::Reject) return;
        if (target.kind == Target::Kind::End) return out.push_back({Edge::To::End, -1, rejected});
        const int to = p_.index_of(target.name);
        if (to < 0) {
            std::vector<std::string> names;
            for (const Step& s : p_.steps) names.push_back(s.name);
            error(target.line, target.col, field + ": `" + target.name + "` is not a step (available: " + join(names) + ")");
        } else if (to <= from) {
            error(target.line, target.col, field + ": `" + target.name + "` comes before or is this same step. Routes only move forward: " +
                                               "that way the program cannot loop and always terminates");
        } else {
            out.push_back({Edge::To::Step, to, rejected});
        }
    }

    // Edges only go forward, so one sweep in file order is enough here and in the rest of the analyses.
    void find_reachable() {
        reachable_.assign(p_.steps.size(), false);
        reachable_[0] = true;
        for (int i = 0; i < p_.step_count(); ++i) {
            if (!reachable(i)) {
                error(p_.step(i).line, p_.step(i).col, "step `" + p_.step(i).name + "` cannot be reached by any route: it would never run");
                continue;
            }
            for (const Edge& e : edges(i)) {
                if (e.to == Edge::To::Step) reachable_[static_cast<std::size_t>(e.step)] = true;
            }
        }
    }

    // Has at least one of `steps` left its output on every path that arrives at step `at`?
    bool always_runs_one_of(const std::set<int>& steps, int at) const {
        std::vector<bool> certain(p_.steps.size(), true);
        certain[0] = false;
        for (int i = 0; i < at; ++i) {
            if (!reachable(i)) continue;
            for (const Edge& e : edges(i)) {
                if (e.to != Edge::To::Step) continue;
                const bool left_output = steps.contains(i) && !e.rejected;
                if (!certain[static_cast<std::size_t>(i)] && !left_output) certain[static_cast<std::size_t>(e.step)] = false;
            }
        }
        return certain[static_cast<std::size_t>(at)];
    }

    // --- references ---

    struct Place {
        int line = 0, col = 0;
    };

    // The type of `step.field`, `item.field`, `item` or several alternatives, as seen from step `i`.
    // Reports the problem and returns nothing if it is not valid.
    std::optional<OutputField> resolve(int i, const std::string& ref, Place at) {
        const std::vector<std::string> parts = alternatives(ref);
        std::optional<OutputField> type;
        std::set<int> steps;
        bool always_there = false;  // a field of the input does not depend on the path
        for (const std::string& part : parts) {
            const bool of_input = part.starts_with("input.");
            always_there |= of_input;
            const std::optional<OutputField> one = part == "item" || part.starts_with("item.") ? resolve_item(i, part, at)
                                                   : of_input                                  ? resolve_input(part, at)
                                                                                               : resolve_field(i, part, at, steps);
            if (!one) return std::nullopt;
            type = type ? common_type(*type, *one) : one;
            if (!type) {
                error(at.line, at.col, "`" + ref + "`: all the alternatives must be of the same type");
                return std::nullopt;
            }
        }
        if (!always_there && !steps.empty() && !always_runs_one_of(steps, i)) {
            error(at.line, at.col, parts.size() == 1 ? "`" + ref + "`: step `" + p_.step(*steps.begin()).name + "` does not always run before `" + p_.step(i).name +
                                                           "` (some path skips it or arrives through a rejection). If another step runs instead, write both: `a.field | b.field`"
                                                     : "`" + ref + "`: some path arrives at `" + p_.step(i).name + "` without any of those steps");
            return std::nullopt;
        }
        return type;
    }

    std::optional<OutputField> resolve_input(const std::string& ref, Place at) {
        const std::string name = ref.substr(ref.find('.') + 1);
        if (const OutputField* field = find_field(p_.input_fields, name)) return *field;
        error(at.line, at.col, p_.takes_fields() ? "`" + name + "` does not exist in the input (available: " + join(names_of(p_.input_fields)) + ")"
                                                 : "`" + ref + "`: the input is a text and has no fields. Declare them at the beginning: input = { " + name + ": string }");
        return std::nullopt;
    }

    std::optional<OutputField> resolve_item(int i, const std::string& ref, Place at) {
        const auto it = items_.find(i);
        if (it == items_.end()) {
            if (!p_.step(i).has_over()) error(at.line, at.col, "`" + ref + "` only exists in a step with `over`");
            return std::nullopt;
        }
        const OutputField& item = it->second.type;
        if (ref == "item") return item;
        const std::string name = ref.substr(ref.find('.') + 1);
        const OutputField* field = item.type == FieldType::Object ? find_field(item.fields, name) : nullptr;
        if (field) return *field;
        error(at.line, at.col, item.type == FieldType::Object ? "`" + name + "` does not exist in the item (available: " + join(names_of(item.fields)) + ")"
                                                              : "`" + ref + "`: the item is " + type_name(item.type) + " and has no fields");
        return std::nullopt;
    }

    std::optional<OutputField> resolve_field(int i, const std::string& ref, Place at, std::set<int>& steps) {
        const std::size_t dot = ref.find('.');
        if (dot == std::string::npos) {
            error(at.line, at.col, "`" + ref + "` is not a valid reference: use `step.field`");
            return std::nullopt;
        }
        const std::string step_name = ref.substr(0, dot), field_name = ref.substr(dot + 1);
        const int k = p_.index_of(step_name);
        if (k < 0) {
            error(at.line, at.col, "`" + ref + "`: `" + step_name + "` is not a step" +
                                       (i > 0 ? " (available: " + join(steps_before(i)) + ")" : " (this is the first step: it only has {input})"));
            return std::nullopt;
        }
        if (k >= i) {
            error(at.line, at.col, "`" + ref + "`: step `" + step_name + "` does not run before `" + p_.step(i).name + "`");
            return std::nullopt;
        }
        const std::vector<OutputField>& fields = p_.step(k).visible_output();
        const OutputField* field = find_field(fields, field_name);
        if (!field) {
            error(at.line, at.col, "`" + field_name + "` does not exist in the output of step `" + step_name + "` (available: " + join(names_of(fields)) + ")");
            return std::nullopt;
        }
        steps.insert(k);
        return *field;
    }

    std::vector<std::string> steps_before(int i) const {
        std::vector<std::string> names;
        for (int k = 0; k < i; ++k) {
            if (always_runs_one_of({k}, i)) names.push_back(p_.step(k).name);
        }
        return names;
    }

    // --- expressions ---

    // What an expression of step `i` can name: the fields in `own` and those of the steps that certainly ran.
    std::vector<Variable> variables(int i, const Expr& expr, const std::vector<OutputField>& own, bool with_item) {
        std::vector<Variable> vars;
        const auto add = [&](const std::string& name, const OutputField& f) {
            if (const auto type = expr_type_of(f)) vars.push_back({name, type});
        };
        for (const OutputField& f : own) add(f.name, f);
        if (const auto it = items_.find(i); with_item && it != items_.end()) {
            add("item", it->second.type);
            for (const OutputField& f : it->second.type.fields) add("item." + f.name, f);
        }
        for (const OutputField& f : p_.input_fields) add("input." + f.name, f);
        for (int k = 0; k < i; ++k) {
            if (!always_runs_one_of({k}, i)) continue;
            for (const OutputField& f : p_.step(k).visible_output()) add(p_.step(k).name + "." + f.name, f);
        }
        add_alternatives(i, expr, vars);
        return vars;
    }

    // `a.x | b.x` is not in the list of variables: it is resolved where it appears.
    void add_alternatives(int i, const Expr& expr, std::vector<Variable>& vars) {
        if (expr.kind == Expr::Kind::Ident && expr.text.find('|') != std::string::npos) {
            const auto type = resolve(i, expr.text, {expr.line, expr.col});
            vars.push_back({expr.text, type ? expr_type_of(*type) : std::nullopt});
        }
        for (const ExprPtr& arg : expr.args) add_alternatives(i, *arg, vars);
    }

    // `what` begins the message if the expression is not a condition.
    void check_condition(const Expr& expr, const std::vector<Variable>& vars, Place at, const std::string& what) {
        const TypeCheck result = check_types(expr, vars);
        for (const Error& e : result.errors) error(e.line, e.col, e.msg);
        if (!result.type || *result.type == ExprType::Bool) return;
        error(at.line, at.col, what + " must give true or false, but this expression gives " + noun(*result.type) +
                                   (*result.type == ExprType::Number ? " (is a comparison missing, such as `< 0.01`?)" : ""));
    }

    // --- `over` ---

    void resolve_over(int i) {
        Step& s = p_.step(i);
        if (!s.has_over() || !reachable(i)) return;
        const std::optional<Items> items = s.split_bytes > 0 ? chunks_of(i) : items_of(i);
        if (!items) return;
        items_[i] = *items;
        if (s.effects == Effects::Once) {
            error(s.line, s.col, "`over` with `effects = once` is not allowed: an interruption would leave it unknown how many items were done");
        }
        for (const OutputField& f : s.output) {
            if (f.is_list()) {
                error(f.line ? f.line : s.line, f.line ? f.col : s.col,
                      "a step with `over` cannot produce a list per item (`" + f.name + "`): there are no lists of lists");
                continue;
            }
            s.published.push_back(OutputField::list_of(f, items->maximum));
        }
    }

    std::optional<Items> chunks_of(int i) {
        const Step& s = p_.step(i);
        if (s.over != "input") {
            const auto source = resolve(i, s.over, {s.over_line, s.over_col});
            if (!source) return std::nullopt;
            if (source->type != FieldType::String) {
                error(s.over_line, s.over_col, "`split` divides a text and `" + s.over + "` is not one");
                return std::nullopt;
            }
        }
        return Items{OutputField{}, s.split_max};
    }

    std::optional<Items> items_of(int i) {
        const Step& s = p_.step(i);
        if (s.over.find('.') == std::string::npos) return items_of_step(i);
        const auto source = resolve(i, s.over, {s.over_line, s.over_col});
        if (!source) return std::nullopt;
        if (!source->is_list()) {
            error(s.over_line, s.over_col, "`over` needs a list and `" + s.over + "` is " + type_name(source->type) +
                                               ": declare it as list(...) in the step that produces it, or divide it with split(...)");
            return std::nullopt;
        }
        return Items{source->item(), source->max_items};
    }

    // `over = step`: each item has the fields that the other step gave for one of its items.
    std::optional<Items> items_of_step(int i) {
        const Step& s = p_.step(i);
        const int k = p_.index_of(s.over);
        if (k < 0 || k >= i || !p_.step(k).has_over()) {
            error(s.over_line, s.over_col, "`over` expects a list from an earlier step (divide.parts), an earlier step with `over`, or split(input, 1500, 32), found `" + s.over + "`");
            return std::nullopt;
        }
        if (!always_runs_one_of({k}, i)) {
            error(s.over_line, s.over_col, "`over`: step `" + s.over + "` does not always run before `" + s.name + "`");
            return std::nullopt;
        }
        const auto source = items_.find(k);
        if (source == items_.end()) return std::nullopt;  // already reported there
        OutputField item;
        item.type = FieldType::Object;
        item.fields = p_.step(k).output;
        return Items{item, source->second.maximum};
    }

    // --- each step ---

    void check_step(int i) {
        const Step& s = p_.step(i);
        if (!reachable(i)) return;  // it already has its error
        if (s.check) check_condition(*s.check, variables(i, *s.check, s.output, true), {s.check_line, s.check_col}, "`check`");
        for (const PromptRef& ref : s.refs) resolve(i, ref.name, {ref.line, ref.col});
        for (const ExecArg& arg : s.args) check_argument(i, arg);
        if (s.called) check_flow_input(i);
        check_effects(s);
        check_route(i);
    }

    // A flow that declares fields must get them all, and one that takes a text must get a text.
    void check_flow_input(int i) {
        const Step& s = p_.step(i);
        const std::vector<OutputField>& wanted = s.called->input_fields;
        if (wanted.empty()) {
            if (!s.data.empty()) error(s.line, s.col, "flow `" + s.flow + "` takes a text, not an object: write `input = \"…\"`");
            return;
        }
        if (s.data.empty()) {
            return error(s.line, s.col, "flow `" + s.flow + "` takes an object with these fields: " + join(names_of(wanted)) + ". Write `input = { … }`");
        }
        for (const DataField& f : s.data) {
            if (const OutputField* field = find_field(wanted, f.name)) check_sent_field(i, f, *field);
            else error(f.line, f.col, "`" + f.name + "` is not in the input of flow `" + s.flow + "` (available: " + join(names_of(wanted)) + ")");
        }
        for (const OutputField& field : wanted) {
            const bool sent = std::any_of(s.data.begin(), s.data.end(), [&](const DataField& f) { return f.name == field.name; });
            if (!sent) error(s.line, s.col, "missing `" + field.name + "` in the input of flow `" + s.flow + "`");
        }
    }

    void check_sent_field(int i, const DataField& sent, const OutputField& wanted) {
        if (sent.ref.empty()) {
            if (const auto problem = validate_response(Json::Object{{sent.name, sent.literal}}, {wanted})) error(sent.line, sent.col, *problem);
            return;
        }
        std::optional<OutputField> type;
        if (sent.ref == "input") {
            type.emplace();
            if (p_.takes_fields()) type->type = FieldType::Object;
            type->fields = p_.input_fields;
        } else {
            const std::size_t before = diagnostics_.size();
            type = resolve(i, sent.ref, {sent.line, sent.col});
            diagnostics_.resize(before);  // a wrong reference is already reported
        }
        if (!type || fits(*type, wanted)) return;
        error(sent.line, sent.col, "`" + sent.name + "` must be " + type_name(wanted.type) + " that flow `" + p_.step(i).flow + "` accepts, and `" + sent.ref +
                                       "` is " + type_name(type->type) + (type->type == wanted.type ? " with other values" : ""));
    }

    // What comes from the model or the input never reaches a command line as free text.
    void check_argument(int i, const ExecArg& arg) {
        if (arg.kind != ExecArg::Kind::Ref) return;
        if (arg.text == "input") {
            return error(arg.line, arg.col, "`input` is the input text, which is not trusted: it cannot go in the arguments of a program (pass it through stdin)");
        }
        const auto type = resolve(i, arg.text, {arg.line, arg.col});
        if (!type) return;
        const std::string name = "`" + arg.text + "`";
        switch (type->type) {
            case FieldType::Number:
            case FieldType::Bool: return;
            case FieldType::List:
                return error(arg.line, arg.col, name + " is a list and cannot go in the arguments of a program (pass it through stdin, one item per line)");
            case FieldType::Object:
                return error(arg.line, arg.col, name + " is an object and cannot go in the arguments of a program (use one of its fields, or pass it through stdin)");
            case FieldType::String:
                return error(arg.line, arg.col, name + " is free text and cannot go in the arguments of a program " +
                                                    "(a text could smuggle anything in there). Pass it through stdin, or declare the field as enum, number or bool");
            case FieldType::Enum:
                for (const std::string& option : type->options) {
                    if (option.starts_with("-")) {
                        error(arg.line, arg.col, name + ": option `" + option + "` starts with `-` and a program could take it for one of its own options");
                    }
                }
        }
    }

    void check_effects(const Step& s) {
        if (s.kind == StepKind::Llm && s.effects != Effects::Unset && s.effects != Effects::Pure) {
            error(s.line, s.col, "model steps are always `pure`: `effects` can only be pure");
        }
        if (s.kind != StepKind::Exec) return;
        if (s.effects == Effects::Unset) {
            error(s.line, s.col, "step `" + s.name + "` runs a program and must declare `effects` (pure, idempotent or once)");
        }
        if (s.effects == Effects::Once && s.retry > 0) {
            error(s.line, s.col, "`effects = once` does not allow `retry`: a step that must not be repeated cannot be retried");
        }
    }

    void check_route(int i) {
        const Route& route = p_.step(i).route;
        if (route.kind == Route::Kind::Match) check_match(i, route);
        for (const WhenArm& arm : route.whens) {
            check_condition(*arm.cond, variables(i, *arm.cond, p_.step(i).visible_output(), false), {arm.line, arm.col}, "the condition of `when`");
        }
    }

    // The field a `match` decides on: one of the step itself (without prefix) or `step.field`.
    std::optional<OutputField> resolve_match_field(int i, const Route& route) {
        if (route.ref.find('.') != std::string::npos) return resolve(i, route.ref, {route.line, route.col});
        const std::vector<OutputField>& own = p_.step(i).visible_output();
        if (const OutputField* field = find_field(own, route.ref)) return *field;
        error(route.line, route.col, "`" + route.ref + "` does not exist in output (available: " + join(names_of(own)) + ")");
        return std::nullopt;
    }

    void check_match(int i, const Route& route) {
        const auto field = resolve_match_field(i, route);
        if (!field) return;
        if (field->type != FieldType::Enum && field->type != FieldType::Bool) {
            return error(route.line, route.col, "`match` decides on an enum or a bool, and `" + route.ref + "` is " + type_name(field->type) +
                                                    ": for numbers use `when` with a comparison, and declare free text as an enum");
        }
        const std::vector<std::string> values = field->type == FieldType::Enum ? field->options : std::vector<std::string>{"true", "false"};
        std::set<std::string> covered;
        for (const MatchArm& arm : route.arms) {
            if (std::find(values.begin(), values.end(), arm.key) == values.end()) {
                error(arm.line, arm.col, "`" + arm.key + "` is not a value of `" + route.ref + "` (available: " + join(values) + ")");
            } else if (!covered.insert(arm.key).second) {
                error(arm.line, arm.col, "value `" + arm.key + "` appears twice in the match");
            }
        }
        if (route.otherwise) return;
        std::vector<std::string> missing;
        for (const std::string& value : values) {
            if (!covered.contains(value)) missing.push_back(value);
        }
        if (missing.empty()) return;
        error(route.line, route.col, "the match does not cover every value of `" + route.ref + "`: missing " + join(missing) + " (add those branches or an `else`)");
    }

    // --- the whole program ---

    // The fields that every accepted response has: those left by the steps of all the paths to an end.
    void find_certain_output() {
        std::vector<std::optional<std::vector<OutputField>>> arriving(p_.steps.size());  // empty: no path has arrived yet
        std::optional<std::vector<OutputField>> at_end;
        arriving[0].emplace();
        for (int i = 0; i < p_.step_count(); ++i) {
            const auto& before = arriving[static_cast<std::size_t>(i)];
            if (!before) continue;
            const std::vector<OutputField> after = merged(*before, p_.step(i).visible_output());
            for (const Edge& e : edges(i)) {
                auto& target = e.to == Edge::To::End ? at_end : arriving[static_cast<std::size_t>(e.step)];
                const std::vector<OutputField>& carried = e.rejected ? *before : after;
                target = target ? in_common(*target, carried) : carried;
            }
        }
        p_.output = at_end.value_or(std::vector<OutputField>{});
    }

    // The fields of `later` replace those of `earlier` with the same name, as in the response of the program.
    static std::vector<OutputField> merged(std::vector<OutputField> earlier, const std::vector<OutputField>& later) {
        for (const OutputField& f : later) {
            std::erase_if(earlier, [&](const OutputField& e) { return e.name == f.name; });
            earlier.push_back(f);
        }
        return earlier;
    }

    static std::vector<OutputField> in_common(const std::vector<OutputField>& a, const std::vector<OutputField>& b) {
        std::vector<OutputField> common;
        for (const OutputField& f : a) {
            const OutputField* other = find_field(b, f.name);
            if (const auto type = other ? common_type(f, *other) : std::nullopt) common.push_back(*type);
        }
        return common;
    }

    // Each one is a maximum on its own: the path with most model calls may not be the one with most programs.
    struct Cost {
        int llm = 0, exec = 0, total = 0;
    };

    // The calls of one step in the worst case.
    Cost worst_cost(int i) const {
        const Step& s = p_.step(i);
        Cost cost;
        switch (s.kind) {
            case StepKind::Llm: cost.llm = cost.total = (1 + s.retry) * (s.fallback_model ? 2 : 1); break;
            case StepKind::Exec: cost.exec = cost.total = 1 + s.retry; break;
            case StepKind::Flow:
                if (s.called) cost = {s.called->worst_llm_calls, s.called->worst_exec_calls, s.called->worst_calls};
                break;
        }
        const auto it = items_.find(i);
        const int times = it == items_.end() ? 1 : it->second.maximum;
        return {cost.llm * times, cost.exec * times, cost.total * times};
    }

    void check_budget() {
        std::vector<Cost> from(p_.steps.size());  // the worst case from each step to the end
        for (int i = p_.step_count() - 1; i >= 0; --i) {
            Cost rest;
            for (const Edge& e : edges(i)) {
                if (e.to != Edge::To::Step) continue;
                const Cost& next = from[static_cast<std::size_t>(e.step)];
                rest = {std::max(rest.llm, next.llm), std::max(rest.exec, next.exec), std::max(rest.total, next.total)};
            }
            const Cost own = worst_cost(i);
            from[static_cast<std::size_t>(i)] = {own.llm + rest.llm, own.exec + rest.exec, own.total + rest.total};
        }
        const Cost worst = from[0];
        p_.worst_llm_calls = worst.llm;
        p_.worst_exec_calls = worst.exec;
        p_.worst_calls = worst.total;
        if (worst.total <= kMaxCallsPerInput) return;
        error(p_.step(0).line, p_.step(0).col,
              "on the worst path one input would make " + std::to_string(worst.total) + " calls (at most " + std::to_string(worst.llm) + " to the model and " +
                  std::to_string(worst.exec) + " to programs) and the maximum is " + std::to_string(kMaxCallsPerInput) +
                  ": reduce `retry`, remove fallbacks or shorten the paths");
    }
};

}  // namespace

void validate_program(Program& program, std::vector<Diagnostic>& diagnostics) { Validator(program, diagnostics).run(); }

}  // namespace rudo
