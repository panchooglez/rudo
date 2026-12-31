// cmd_new.cpp · `rudo new <folder>`: creates a project with an example that works.
#include <fstream>
#include <string>

#include "cli/commands.hpp"
#include "cli/exit_codes.hpp"
#include "cli/screen.hpp"
#include "cli/usage.hpp"
#include "cli/args.hpp"
#include "core/json.hpp"
#include "core/paths.hpp"
#include "core/text.hpp"
#include "core/version.hpp"
#include "project/config.hpp"

namespace rudo::cli {
namespace {

struct TemplateFile {
    const char* path;
    const char* contents;
};

constexpr TemplateFile kFiles[] = {
    {"flows/extract.flow", R"(# Reads an invoice. Try it with: rudo run extract inputs/
flow extract
input = text                       # what one input is: a whole file. Others: lines, paragraphs, csv, jsonl,
                                   # { name: type } for JSON, or exec "program"

step read
  model  = "small"                 # a name of rudo.json
  prompt = """
Copy the data of this invoice exactly as it is written, even if it does not add up.
base is the net amount before VAT, vat is the amount of VAT, and total is what must be paid.

{input}
"""
  output = { supplier: string, base: number, vat: number, total: number }
  check  = abs(base + vat - total) < 0.01
)"},
    {"inputs/invoice-01.txt", "Paper Moon Ltd\nInvoice 2026-014\nPaper, 20 boxes\nNet amount: 100.00\nVAT 21%: 21.00\nTotal to pay: 121.00\n"},
    {"tests/extract.jsonl",
     R"({"id": "simple", "input_file": "../inputs/invoice-01.txt", "expect": {"supplier": "Paper Moon Ltd", "total": 121}}
{"id": "two-lines", "input": "ACME Tools\nDrill 80.00\nBits 20.00\nNet 100.00, VAT 10% 10.00, total 110.00", "expect": {"base": 100, "vat": 10, "total": 110}}
{"id": "does-not-add-up", "input": "Dodgy Ltd\nNet 100.00, VAT 21.00, total 250.00", "expect_reject": true}
)"},
    {"README.md", R"(# {name}

A project of rudo, the flow language for small local models.

    rudo doctor                  is it all right, and does this computer have what it needs?
    rudo run extract inputs/     processes a folder; the results go to results/
    rudo test                    measures every flow that has cases in tests/

- `flows/` one file per flow
- `tests/` the cases of each flow, with the same name
- `programs/` and `contexts/` what the flows use, declared in `rudo.json`
)"},
};

std::string project_file(const std::string& name) {
    const std::string_view version = rudo_version();
    const Json::Object models{{"small", "qwen3:4b-instruct"}};
    return dump_pretty(Json::Object{{"name", name},
                                    {"version", "0.1.0"},
                                    {"rudo", ">=" + std::string(version.substr(0, version.rfind('.')))},
                                    {"models", models},
                                    {"programs", Json::Object{}},
                                    {"contexts", Json::Object{}}}) +
           "\n";
}

std::string with_name(std::string text, const std::string& name) {
    constexpr std::string_view kMark = "{name}";
    if (const std::size_t at = text.find(kMark); at != std::string::npos) text.replace(at, kMark.size(), name);
    return text;
}

Result<void> create_file(const fs::path& path, const std::string& contents) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary);
    out << contents;
    out.close();
    if (!out) return fail("Cannot write `" + to_utf8(path) + "`.");
    return {};
}

Result<void> create_project(const fs::path& root) {
    std::error_code ec;
    if (fs::exists(root, ec) && !(fs::is_directory(root, ec) && fs::is_empty(root, ec))) {
        return fail("`" + to_utf8(root) + "` already exists and is not an empty folder.");
    }
    const std::string name = to_utf8(fs::absolute(root, ec).lexically_normal().filename());
    if (const Result<void> created = create_file(root / kProjectFile, project_file(name)); !created) return created;
    for (const TemplateFile& file : kFiles) {
        const std::string contents = std::string_view(file.path) == "README.md" ? with_name(file.contents, name) : file.contents;
        if (const Result<void> created = create_file(root / file.path, contents); !created) return created;
    }
    for (const char* folder : {"programs", "contexts", "results"}) {
        fs::create_directories(root / folder, ec);
        if (ec) return fail("Cannot create the folder `" + to_utf8(root / folder) + "`: " + ec.message());
    }
    return {};
}

}  // namespace

int cmd_new(int argc, char** argv) {
    const Result<Args> args = Args::parse(argc, argv, {.min_positional = 1, .max_positional = 1});
    if (!args) return usage(argv[1], args.error());
    std::string folder = args->at(0);
    while (folder.size() > 1 && (folder.ends_with('/') || folder.ends_with('\\'))) folder.pop_back();
    if (const Result<void> created = create_project(from_utf8(folder)); !created) return report(created.error());
    const auto step = [](const std::string& command, const std::string& what) { print("  " + style().cyan(what.empty() ? command : pad_right(command, 29)) + style().dim(what)); };
    print(style().green(kGood) + " Project created in " + style().bold(folder) + "\n");
    step("cd " + folder, "");
    step("rudo doctor", "is everything ready?");
    step("rudo run extract inputs/", "each file is an input; the results go to results/");
    step("rudo test", "measures the flow against tests/extract.jsonl");
    return kExitOk;
}

}  // namespace rudo::cli
