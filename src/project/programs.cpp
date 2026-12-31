#include "project/programs.hpp"

#include <cstdlib>
#include <fstream>

#include "core/host.hpp"
#include "core/json.hpp"
#include "core/sha256.hpp"

namespace rudo {
namespace {

// The value of `key` in an object, to change it. Null if it is not an object or lacks the key.
Json* member(Json* object, std::string_view key) {
    auto* members = object ? std::get_if<Json::Object>(&object->v) : nullptr;
    if (!members) return nullptr;
    for (auto& [name, value] : *members) {
        if (name == key) return &value;
    }
    return nullptr;
}

// A script has one fingerprint; a binary is different on each platform and has one for each.
Json fingerprint_entry(const AllowedProgram& program, const std::string& hash, const Json* current) {
    if (program.is_script()) return hash;
    Json::Object by_platform = as_object(current) ? *as_object(current) : Json::Object{};
    set(by_platform, kPlatform, hash);
    return by_platform;
}

}  // namespace

std::optional<std::string> sha256_of_file(const fs::path& path, bool as_text) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    Sha256 hash;
    std::string chunk;
    while (in) {
        chunk.resize(1 << 16);
        in.read(chunk.data(), static_cast<std::streamsize>(chunk.size()));
        chunk.resize(static_cast<std::size_t>(in.gcount()));
        if (as_text) std::erase(chunk, '\r');
        hash.update(chunk);
    }
    return hash.hex();
}

std::optional<fs::path> find_executable(const std::string& name) {
    std::error_code ec;
    if (name.find_first_of("/\\") != std::string::npos) {
        const fs::path path = fs::absolute(from_utf8(name), ec);
        return fs::is_regular_file(path, ec) ? std::optional(path) : std::nullopt;
    }
    const char* env = std::getenv("PATH");
    std::string_view folders = env ? env : "";
    while (!folders.empty()) {
        const std::size_t end = folders.find(kPathListSeparator);
        const std::string_view folder = folders.substr(0, end);
        folders.remove_prefix(end == std::string_view::npos ? folders.size() : end + 1);
        if (folder.empty()) continue;
        fs::path candidate = from_utf8(folder) / from_utf8(name);
        if (kWindows && candidate.extension() != ".exe") candidate += ".exe";
        if (fs::is_regular_file(candidate, ec)) return candidate;
    }
    return std::nullopt;
}

std::optional<std::string> verify_program(const AllowedProgram& program) {
    const std::string who = "program `" + program.name + "`";
    std::error_code ec;
    if (!fs::is_regular_file(program.path, ec)) return who + " does not exist at `" + to_utf8(program.path) + "`";
    if (program.is_script() && !find_executable(program.interpreter.front())) {
        return who + " needs `" + program.interpreter.front() + "`, which is not in the PATH";
    }
    if (program.sha256.empty()) return std::nullopt;
    const auto actual = sha256_of_file(program.path, program.is_script());
    if (!actual) return "cannot read `" + to_utf8(program.path) + "`";
    if (*actual == program.sha256) return std::nullopt;
    return who + " has changed since its fingerprint was pinned. If the change is yours, accept it with: rudo trust " + program.name;
}

std::optional<std::string> pin_programs(ProjectConfig& config, std::string_view text, const std::vector<std::string>& names) {
    Result<Json> json = parse(text);
    if (!json) return std::nullopt;
    Json* const programs = member(&*json, "programs");
    bool changed = false;
    for (const std::string& name : names) {
        const auto it = config.programs.find(name);
        Json* const entry = member(programs, name);
        if (it == config.programs.end() || !it->second.sha256.empty() || !entry) continue;
        AllowedProgram& program = it->second;
        const auto hash = sha256_of_file(program.path, program.is_script());
        if (!hash) continue;
        program.sha256 = *hash;
        set(std::get<Json::Object>(entry->v), "sha256", fingerprint_entry(program, *hash, member(entry, "sha256")));
        changed = true;
    }
    if (!changed) return std::nullopt;
    return dump_pretty(*json) + "\n";
}

std::optional<std::string> repin_program(ProjectConfig& config, std::string_view text, const std::string& name) {
    const auto it = config.programs.find(name);
    if (it == config.programs.end()) return std::nullopt;
    it->second.sha256.clear();
    return pin_programs(config, text, {name});
}

}  // namespace rudo
