#include "eval/cases.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include "core/text.hpp"
#include "lang/refs.hpp"
#include "lang/schema.hpp"

namespace rudo {
namespace {

constexpr double kNumberTolerance = 0.01;
constexpr double kRoundingError = 1e-9;  // of a difference that is exactly the tolerance

// Reads the case of one line. Every problem is an Error without position: the caller knows the line.
class CaseReader {
public:
    CaseReader(const Program& program, const ReadInputFn& read_input) : program_(program), read_input_(read_input), keys_(expect_keys(program)) {}

    Result<TestCase> read(std::string_view line) {
        const Result<Json> json = parse(line);
        if (!json) return fail("invalid JSON: " + json.error().msg + " (column " + std::to_string(json.error().col) + ")");
        TestCase c;
        c.id = string_or(*json, "id", "");
        if (c.id.empty()) return fail("missing `id` (a text)");
        if (!ids_.insert(c.id).second) return fail("id `" + c.id + "` is repeated");
        for (const auto read_part : {&CaseReader::read_step, &CaseReader::read_text, &CaseReader::read_expectation}) {
            if (const Result<void> part = (this->*read_part)(*json, c); !part) return fail("case `" + c.id + "`: " + part.error().msg);
        }
        return c;
    }

private:
    const Program& program_;
    const ReadInputFn& read_input_;
    const std::vector<ExpectKey> keys_;
    std::set<std::string> ids_;

    Result<void> read_step(const Json& json, TestCase& c) const {
        const Json* step = get(json, "step");
        const Json* given = get(json, "given");
        if (!step) return given ? fail("`given` is only for the cases of a single step (add `step`)") : Result<void>{};
        if (!as_string(step)) return fail("`step` must be the name of a step of the flow");
        const int index = program_.index_of(*as_string(step));
        if (index < 0) return fail("`" + *as_string(step) + "` is not a step of the flow");
        c.step = *as_string(step);
        if (given && !as_object(given)) return fail("`given` must be an object, such as {\"extract.total\": 121}");
        if (given) c.given = *as_object(given);
        for (const auto& [name, value] : c.given) {
            const auto key = std::find_if(keys_.begin(), keys_.end(), [&](const ExpectKey& k) { return k.key == name; });
            if (key == keys_.end() || name.find('.') == std::string::npos) return fail("`given`: `" + name + "` is not a `step.field` of the flow");
            if (const Result<void> ok = check_value(*key, value); !ok) return ok;
        }
        return check_given_is_enough(program_.step(index), c.given, get(json, "input") || get(json, "input_file"));
    }

    // Does the step have a value for everything it uses from earlier steps?
    static Result<void> check_given_is_enough(const Step& step, const Json::Object& given, bool has_input) {
        std::vector<std::string> used;
        for (const PromptRef& ref : step.refs) used.push_back(ref.name);
        for (const ExecArg& arg : step.args) {
            if (arg.kind == ExecArg::Kind::Ref) used.push_back(arg.text);
        }
        if (step.check) collect_names(*step.check, used);
        if (step.has_over() && step.over != "input") used.push_back(step.over);
        for (const std::string& ref : used) {
            if (ref.find("input.") != std::string::npos) {  // alone or as one of the alternatives
                if (has_input) continue;
                return fail("step `" + step.name + "` uses `" + ref + "`: the case needs an `input`");
            }
            if (is_field_reference(ref) && !ref.starts_with("item.") && !find_ref(given, ref)) {
                return fail("step `" + step.name + "` uses `" + ref + "`: put its value in `given`");
            }
        }
        return {};
    }

    Result<void> read_text(const Json& json, TestCase& c) const {
        const Json* input = get(json, "input");
        const std::string* text = as_string(input);
        const std::string* file = as_string(get(json, "input_file"));
        if (input && file) return fail("it has `input` and `input_file`: only one of them");
        if (input) {
            if (!text && !program_.takes_fields()) return fail("`input` must be a text");
            c.input = text ? *text : dump(*input);
            return check_fields(c);
        }
        if (!file) return c.is_single_step() ? Result<void>{} : fail("it needs `input` (the text) or `input_file` (a file)");
        std::optional<std::string> contents = read_input_(*file);
        if (!contents) return fail("cannot read `" + *file + "`");
        c.input = std::move(*contents);
        return check_fields(c);
    }

    // In a flow with `input = { … }`, a case with a wrong object would measure nothing.
    Result<void> check_fields(const TestCase& c) const {
        if (!program_.takes_fields()) return {};
        const Result<Json> object = parse(c.input);
        if (!object) return fail("its input must be a JSON object: " + object.error().msg);
        if (const auto problem = validate_response(*object, program_.input_fields)) return fail("its input is not valid: " + *problem);
        return {};
    }

    Result<void> read_expectation(const Json& json, TestCase& c) const {
        const Json* reject = get(json, "expect_reject");
        const Json* expect = get(json, "expect");
        if (reject && !as_bool(reject)) return fail("`expect_reject` must be true or false");
        c.expect_reject = reject && *as_bool(reject);
        c.scored = c.expect_reject || expect;
        if (!expect) return {};
        if (c.expect_reject) return fail("it has `expect_reject` and `expect`: choose one (if it must be rejected there is no right answer)");
        if (!as_object(expect)) return fail("`expect` must be an object");
        c.expect = *as_object(expect);
        if (c.expect.empty()) return fail("it has an empty `expect`: it would score nothing");
        const std::vector<ExpectKey> keys = c.is_single_step() ? expect_keys(program_.step(program_.index_of(c.step))) : keys_;
        for (const auto& [name, value] : c.expect) {
            const auto key = std::find_if(keys.begin(), keys.end(), [&](const ExpectKey& k) { return k.key == name; });
            if (key == keys.end()) return fail("`" + name + "` does not exist in output (available: " + available(keys) + ")");
            if (const Result<void> ok = check_value(*key, value); !ok) return ok;
        }
        return {};
    }

    // The short names; `step.field` only for those that have no other.
    static std::string available(const std::vector<ExpectKey>& keys) {
        const auto has_short_name = [&](const ExpectKey& k) {
            return std::any_of(keys.begin(), keys.end(), [&](const ExpectKey& other) { return other.key == k.field.name && other.step == k.step; });
        };
        std::vector<std::string> names;
        for (const ExpectKey& k : keys) {
            if (k.key == k.field.name || !has_short_name(k)) names.push_back(k.key);
        }
        return join(names);
    }

    static Result<void> check_value(const ExpectKey& key, const Json& value) {
        const OutputField& field = key.field;
        if (!values_match(field, value, value)) {  // a value always matches itself if its type is right
            return fail("`" + key.key + "` must be " + (field.type == FieldType::Enum ? "one of the values of the enum" : type_name(field.type)));
        }
        if (field.type == FieldType::Enum && std::find(field.options.begin(), field.options.end(), *as_string(&value)) == field.options.end()) {
            return fail("`" + key.key + "` is `" + *as_string(&value) + "` and must be one of `" + join(field.options, "`, `") + "`");
        }
        return {};
    }
};

bool lists_match(const OutputField& field, const Json::Array& expected, const Json::Array& actual) {
    if (expected.size() != actual.size() || expected.size() > static_cast<std::size_t>(field.max_items)) return false;
    const OutputField item = field.item();
    for (std::size_t i = 0; i < expected.size(); ++i) {
        if (!values_match(item, expected[i], actual[i])) return false;
    }
    return true;
}

bool objects_match(const OutputField& field, const Json& expected, const Json& actual) {
    return std::all_of(field.fields.begin(), field.fields.end(), [&](const OutputField& f) {
        const Json* e = get(expected, f.name);
        const Json* a = get(actual, f.name);
        return e && a && values_match(f, *e, *a);
    });
}

}  // namespace

std::vector<ExpectKey> expect_keys(const Step& step) {
    std::vector<ExpectKey> keys;
    for (const OutputField& f : step.visible_output()) {
        keys.push_back({step.name + "." + f.name, step.name, f});
        keys.push_back({f.name, step.name, f});
    }
    return keys;
}

std::vector<ExpectKey> expect_keys(const Program& p) {
    std::map<std::string, int> steps_with;  // field → how many steps have it
    for (const Step& s : p.steps) {
        for (const OutputField& f : s.visible_output()) ++steps_with[f.name];
    }
    std::vector<ExpectKey> keys;
    for (const Step& s : p.steps) {
        for (const ExpectKey& k : expect_keys(s)) {
            if (k.key != k.field.name || steps_with[k.field.name] == 1) keys.push_back(k);
        }
    }
    return keys;
}

bool values_match(const OutputField& field, const Json& expected, const Json& actual) {
    switch (field.type) {
        case FieldType::Number: {
            const double* e = as_number(&expected);
            const double* a = as_number(&actual);
            return e && a && std::abs(*e - *a) <= kNumberTolerance + kRoundingError;
        }
        case FieldType::String: {
            const std::string* e = as_string(&expected);
            const std::string* a = as_string(&actual);
            return e && a && trim(*e) == trim(*a);
        }
        case FieldType::Bool: return as_bool(&expected) && as_bool(&actual) && expected == actual;
        case FieldType::Enum: return as_string(&expected) && as_string(&actual) && expected == actual;
        case FieldType::Object: return as_object(&expected) && as_object(&actual) && objects_match(field, expected, actual);
        case FieldType::List: {
            const Json::Array* e = as_array(&expected);
            const Json::Array* a = as_array(&actual);
            return e && a && lists_match(field, *e, *a);
        }
    }
    return false;
}

Result<std::vector<TestCase>> parse_cases(std::string_view text, const Program& program, const ReadInputFn& read_input) {
    CaseReader reader(program, read_input);
    std::vector<TestCase> cases;
    int line_number = 0;
    for (const std::string_view line : split_lines(text)) {
        ++line_number;
        if (is_blank(line)) continue;
        Result<TestCase> one = reader.read(line);
        if (!one) return fail_at(line_number, 0, one.error().msg);
        cases.push_back(std::move(*one));
    }
    if (cases.empty()) return fail("there are no cases");
    return cases;
}

Result<std::vector<TestCase>> read_cases(const fs::path& file, const Program& program) {
    const auto text = read_file(file);
    if (!text) return fail("Cannot open `" + to_utf8(file) + "`.");
    auto cases = parse_cases(*text, program, [&](const std::string& path) { return read_file(file.parent_path() / from_utf8(path)); });
    if (!cases) return fail(to_utf8(file) + ":" + std::to_string(cases.error().line) + ": " + cases.error().msg);
    return cases;
}

}  // namespace rudo
