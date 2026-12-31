#include "project/config.hpp"

#include <algorithm>
#include <cmath>

#include "core/host.hpp"
#include "core/json.hpp"
#include "core/text.hpp"
#include "core/version.hpp"

namespace rudo {
namespace {

// Each key is read by its own function: it returns the problem, or nothing if the value is correct.
using Problem = std::optional<std::string>;

constexpr const char* kNameRule = "the name can only contain letters, digits and _, and cannot start with a digit";

const std::string* as_filled_string(const Json& v) {
    const std::string* s = as_string(&v);
    return s && !s->empty() ? s : nullptr;
}

std::optional<int> whole_number(const Json& v, double low, double high) {
    const double* d = as_number(&v);
    if (!d || *d != std::floor(*d) || *d < low || *d > high) return std::nullopt;
    return static_cast<int>(*d);
}

// --- one program ---

Problem read_whole(const Json& v, const char* key, int low, int high, const char* unit, int& out) {
    const std::optional<int> n = whole_number(v, low, high);
    if (!n) {
        return "`" + std::string(key) + "` must be an integer between " + std::to_string(low) + " and " + std::to_string(high) + " (" + unit + ")";
    }
    out = *n;
    return std::nullopt;
}

Problem read_path(const Json& v, AllowedProgram& p) {
    const std::string* path = as_filled_string(v);
    if (!path) return "`path` must be a text";
    p.path = from_utf8(*path);
    return std::nullopt;
}

// A fingerprint, or an object with one per platform.
Problem read_sha256(const Json& v, AllowedProgram& p) {
    const Json* mine = as_object(&v) ? get(v, kPlatform) : &v;
    if (!mine) return std::nullopt;  // no fingerprint for this platform: it will be pinned
    const std::string* text = as_string(mine);
    const std::string hash = text ? to_lower(*text) : std::string();
    if (hash.size() != 64 || hash.find_first_not_of("0123456789abcdef") != std::string::npos) {
        return "`sha256` must have 64 hexadecimal digits (delete it and rudo will write it again)";
    }
    p.sha256 = hash;
    return std::nullopt;
}

Problem read_interpreter(const Json& v, AllowedProgram& p) {
    const Json::Array words = as_array(&v) ? *as_array(&v) : Json::Array{v};
    for (const Json& word : words) {
        const std::string* text = as_filled_string(word);
        if (!text) return "`interpreter` must be a text or a list of texts, such as [\"python3\"]";
        p.interpreter.push_back(*text);
    }
    return words.empty() ? Problem("`interpreter` cannot be empty") : std::nullopt;
}

Problem read_max_output(const Json& v, AllowedProgram& p) {
    int bytes = 0;
    const Problem bad = read_whole(v, "max_output", 1, static_cast<int>(kMaxExecOutput), "bytes", bytes);
    if (!bad) p.max_output = static_cast<std::size_t>(bytes);
    return bad;
}

Problem read_ok_exit(const Json& v, AllowedProgram& p) {
    const Json::Array* codes = as_array(&v);
    if (!codes || codes->empty()) return "`ok_exit` must be a list of integers, such as [0]";
    p.ok_exit.clear();
    for (const Json& item : *codes) {
        const std::optional<int> code = whole_number(item, 0, 255);
        if (!code) return "`ok_exit` only accepts integers between 0 and 255";
        p.ok_exit.push_back(*code);
    }
    return std::nullopt;
}

Problem read_env(const Json& v, AllowedProgram& p) {
    if (const std::string* preset = as_string(&v); preset && *preset == "system") {
        p.env.assign(kSystemVariables.begin(), kSystemVariables.end());
        return std::nullopt;
    }
    const Json::Array* names = as_array(&v);
    if (!names) return "`env` must be a list of variable names, or \"system\"";
    for (const Json& item : *names) {
        const std::string* name = as_filled_string(item);
        if (!name || name->find('=') != std::string::npos) return "`env` only accepts variable names (without `=`)";
        p.env.push_back(*name);
    }
    return std::nullopt;
}

Problem read_program_key(const std::string& key, const Json& v, AllowedProgram& p) {
    if (key == "path") return read_path(v, p);
    if (key == "sha256") return read_sha256(v, p);
    if (key == "interpreter") return read_interpreter(v, p);
    if (key == "timeout") return read_whole(v, "timeout", 1, kMaxExecTimeoutSec, "seconds", p.timeout_sec);
    if (key == "memory_mb") return read_whole(v, "memory_mb", kMinMemoryMb, kMaxMemoryMb, "megabytes", p.memory_mb);
    if (key == "max_output") return read_max_output(v, p);
    if (key == "ok_exit") return read_ok_exit(v, p);
    if (key == "env") return read_env(v, p);
    return "unknown key `" + key + "` (valid: path, interpreter, sha256, timeout, memory_mb, max_output, ok_exit, env)";
}

// How to launch a script, according to its extension.
std::vector<std::string> default_interpreter(const std::string& extension) {
    if (extension == ".py") return {kWindows ? "python" : "python3"};
    if (extension == ".js" || extension == ".mjs") return {"node"};
    if (extension == ".sh") return {"sh"};
    if (extension == ".ps1") return {kWindows ? "powershell" : "pwsh", "-NoProfile", "-NonInteractive", "-File"};
    if (extension == ".rb") return {"ruby"};
    return {};
}

fs::path resolve(const fs::path& base, const fs::path& path) { return (path.is_relative() ? base / path : path).lexically_normal(); }

Problem read_program(const Json& entry, const fs::path& base, AllowedProgram& p) {
    const Json::Object* keys = as_object(&entry);
    if (!keys) return "expected an object";
    for (const auto& [key, value] : *keys) {
        if (Problem bad = read_program_key(key, value, p)) return bad;
    }
    if (p.path.empty()) return "missing `path`";
    const std::string extension = to_lower(to_utf8(p.path.extension()));
    if (extension == ".bat" || extension == ".cmd") {
        return ".bat and .cmd files are not accepted: their arguments cannot be passed safely";
    }
    if (p.interpreter.empty()) p.interpreter = default_interpreter(extension);
    p.path = resolve(base, p.path);
    std::error_code ec;
    if (kWindows && !p.is_script() && !fs::is_regular_file(p.path, ec)) {
        fs::path with_exe = p.path;
        with_exe += ".exe";
        if (fs::is_regular_file(with_exe, ec)) p.path = with_exe;
    }
    return std::nullopt;
}

// --- the sections of the file ---

Problem read_text(const std::string& key, const Json& v, std::string& out) {
    const std::string* text = as_filled_string(v);
    if (!text) return "`" + key + "` must be a text";
    out = *text;
    return std::nullopt;
}

// Reads an object name → value, with one call per member.
template <class ReadMember>
Problem read_section(const Json& v, const char* key, const char* kind, const char* what, ReadMember read_member) {
    const Json::Object* members = as_object(&v);
    if (!members) return "`" + std::string(key) + "` must be an object name → " + what;
    for (const auto& [name, value] : *members) {
        const std::string where = std::string(kind) + " `" + name + "`: ";
        if (!is_identifier(name)) return where + kNameRule;
        if (const Problem bad = read_member(name, value)) return where + *bad;
    }
    return std::nullopt;
}

Problem read_models(const Json& v, ProjectConfig& out) {
    return read_section(v, "models", "model", "model of the engine", [&](const std::string& name, const Json& value) -> Problem {
        const std::string* model = as_filled_string(value);
        if (!model) return "must be the name of a model, such as \"qwen3:4b-instruct\"";
        return out.models.emplace(name, *model).second ? std::nullopt : Problem("repeated");
    });
}

Problem read_programs(const Json& v, ProjectConfig& out) {
    return read_section(v, "programs", "program", "program", [&](const std::string& name, const Json& value) -> Problem {
        AllowedProgram program;
        program.name = name;
        if (Problem bad = read_program(value, out.root(), program)) return bad;
        return out.programs.emplace(name, std::move(program)).second ? std::nullopt : Problem("repeated");
    });
}

Problem read_contexts(const Json& v, ProjectConfig& out) {
    return read_section(v, "contexts", "context", "folder", [&](const std::string& name, const Json& value) -> Problem {
        const std::string* folder = as_filled_string(value);
        if (!folder) return "must be the path of a folder";
        return out.contexts.emplace(name, resolve(out.root(), from_utf8(*folder))).second ? std::nullopt : Problem("repeated");
    });
}

Problem read_requirement(const Json& v) {
    std::string requirement;
    if (Problem bad = read_text("rudo", v, requirement)) return bad;
    return version_problem(requirement);
}

Problem read_key(const std::string& key, const Json& v, ProjectConfig& out) {
    if (key == "name") return read_text(key, v, out.name);
    if (key == "version") return read_text(key, v, out.version);
    if (key == "rudo") return read_requirement(v);
    if (key == "models") return read_models(v, out);
    if (key == "model_timeout") return read_whole(v, "model_timeout", 1, kMaxModelTimeoutSec, "seconds", out.model_timeout_sec);
    if (key == "programs") return read_programs(v, out);
    if (key == "contexts") return read_contexts(v, out);
    return "unknown key `" + key + "` (valid: name, version, rudo, models, model_timeout, programs, contexts)";
}

}  // namespace

Result<ProjectConfig> parse_project(std::string_view text, const fs::path& file) {
    const auto problem = [&](const std::string& msg) { return fail(to_utf8(file) + ": " + msg); };
    const Result<Json> json = parse(text);
    if (!json) return problem("invalid JSON: " + json.error().msg + " (line " + std::to_string(json.error().line) + ")");
    const Json::Object* keys = as_object(&*json);
    if (!keys) return problem("expected an object");

    ProjectConfig config;
    config.file = file;
    for (const auto& [key, value] : *keys) {
        if (const Problem bad = read_key(key, value, config)) return problem(*bad);
    }
    return config;
}

std::optional<fs::path> find_project_file(fs::path start) {
    std::error_code ec;
    start = fs::absolute(start, ec).lexically_normal();
    for (fs::path folder = start; !folder.empty(); folder = folder.parent_path()) {
        const fs::path candidate = folder / kProjectFile;
        if (fs::is_regular_file(candidate, ec)) return candidate;
        if (folder == folder.parent_path()) break;
    }
    return std::nullopt;
}

}  // namespace rudo
