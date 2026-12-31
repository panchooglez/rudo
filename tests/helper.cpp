// helper.cpp · a test program to exercise the real process runner (platform/process_*.cpp).
// It is not part of rudo: it is only built for the tests.
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

#include <chrono>
#include <filesystem>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <iterator>
#include <string>
#include <thread>

extern char** environ;

#ifdef _WIN32

// The MinGW startup code expands wildcards (*.txt) in the arguments; not here.
extern "C" {
int _CRT_glob = 0;
}
#endif

static void pause_ms(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

static std::string esc(const std::string& s) {
    std::string out;
    for (const unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char b[8];
                    std::snprintf(b, sizeof b, "\\u%04x", c);
                    out += b;
                } else {
                    out += static_cast<char>(c);
                }
        }
    }
    return out;
}

int main(int argc, char** argv) {
    const std::string mode = argc > 1 ? argv[1] : "";
    if (mode == "echo") {  // prints the argument as is
        std::fputs(argc > 2 ? argv[2] : "", stdout);
    } else if (mode == "args") {  // {"args":[...]}
        std::string out = "{\"args\":[";
        for (int i = 2; i < argc; ++i) out += std::string(i > 2 ? "," : "") + "\"" + esc(argv[i]) + "\"";
        std::fputs((out + "]}").c_str(), stdout);
    } else if (mode == "stdin") {  // {"stdin":"..."}
        const std::string data((std::istreambuf_iterator<char>(std::cin)), std::istreambuf_iterator<char>());
        std::fputs(("{\"stdin\":\"" + esc(data) + "\",\"bytes\":" + std::to_string(data.size()) + "}").c_str(), stdout);
    } else if (mode == "env") {  // {"n":N,"vars":"A=1;B=2"}
        int n = 0;
        std::string vars;
        for (char** e = environ; e && *e; ++e) {
            ++n;
            vars += std::string(vars.empty() ? "" : ";") + *e;
        }
        std::fputs(("{\"n\":" + std::to_string(n) + ",\"vars\":\"" + esc(vars) + "\"}").c_str(), stdout);
    } else if (mode == "cwd") {
        std::fputs(("{\"cwd\":\"" + esc(std::filesystem::current_path().string()) + "\"}").c_str(), stdout);
    } else if (mode == "sleep") {
        pause_ms(std::atoi(argc > 2 ? argv[2] : "1000"));
        std::fputs("{\"slept\":true}", stdout);
    } else if (mode == "exit") {
        std::fputs("{\"a\":1}", stdout);
        std::fputs("test failure", stderr);
        return std::atoi(argc > 2 ? argv[2] : "1");
    } else if (mode == "huge") {  // writes N bytes
        long long n = std::atoll(argc > 2 ? argv[2] : "0");
        const std::string chunk(4096, 'a');
        while (n > 0) {
            const size_t k = static_cast<size_t>(n < 4096 ? n : 4096);
            if (std::fwrite(chunk.data(), 1, k, stdout) != k) break;
            n -= static_cast<long long>(k);
        }
    } else if (mode == "hang_stdin") {  // does not read its stdin and falls asleep
        pause_ms(60000);
    } else if (mode == "child" || mode == "stray") {  // launches a grandchild that writes a file after 1.5 s, and ends right away
        const std::string marker = argc > 2 ? argv[2] : "mark.txt";
#ifdef _WIN32
        char self[MAX_PATH * 2];
        GetModuleFileNameA(nullptr, self, sizeof self);
        std::string cmd = std::string("\"") + self + "\" grandchild \"" + marker + "\"";
        STARTUPINFOA si{};
        si.cb = sizeof si;
        PROCESS_INFORMATION pi{};
        CreateProcessA(self, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
#else
        std::fflush(stdout);
        if (fork() == 0) {
            if (mode == "stray") setsid();  // in another session: killing the group does not reach it
            execl(argv[0], argv[0], "grandchild", marker.c_str(), static_cast<char*>(nullptr));
        }
        if (argc > 3) pause_ms(60000);
#endif
        std::fputs("{\"launched\":true}", stdout);
    } else if (mode == "grandchild") {
        pause_ms(1500);
        if (FILE* f = std::fopen(argc > 2 ? argv[2] : "mark.txt", "w")) {
            std::fputs("alive", f);
            std::fclose(f);
        }
    } else if (mode == "mark") {  // mark <file> <json>: records that it ran (a visible effect) and returns the JSON
        if (FILE* f = std::fopen(argc > 2 ? argv[2] : "mark.txt", "a")) {
            std::fputs("executed\n", f);
            std::fclose(f);
        }
        std::fputs(argc > 3 ? argv[3] : "{}", stdout);
    } else if (mode == "calc") {  // calc <base> <kind>  →  {"vat":..,"total":..}
        const double base = std::atof(argc > 2 ? argv[2] : "0");
        const std::string kind = argc > 3 ? argv[3] : "general";
        const double rate = kind == "reduced" ? 0.10 : 0.21;
        const double vat = static_cast<double>(static_cast<long long>(base * rate * 100.0 + 0.5)) / 100.0;
        char b[128];
        std::snprintf(b, sizeof b, "{\"vat\":%.2f,\"total\":%.2f}", vat, base + vat);
        std::fputs(b, stdout);
    } else if (mode == "noread_write") {  // writes a lot to stderr and stdout at once, without reading stdin
        const std::string chunk(8192, 'e');
        for (int i = 0; i < 64; ++i) {
            std::fwrite(chunk.data(), 1, chunk.size(), stderr);
            std::fwrite(chunk.data(), 1, chunk.size(), stdout);
        }
    } else if (mode == "alloc") {  // asks for memory until the system refuses
        size_t total = 0;
        for (int i = 0; i < 2000; ++i) {
            void* p = std::malloc(16u << 20);
            if (!p) break;
            std::memset(p, 1, 16u << 20);
            total += 16u << 20;
        }
        std::fputs(("{\"total\":" + std::to_string(total) + "}").c_str(), stdout);
    } else {
        std::fputs("unknown mode", stderr);
        return 64;
    }
    return 0;
}
