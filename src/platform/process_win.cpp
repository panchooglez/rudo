// process_win.cpp · launches programs on Windows. It is the only file that touches the process API.
//
//   - CreateProcessW with the exact path (it never searches the PATH) and arguments as a list;
//   - empty environment (only what the caller asks for) and its own working folder;
//   - the child is born suspended, enters a Job Object and only then starts: neither it nor its
//     children escape. The Job limits memory, forbids touching the desktop and, when it is closed or
//     time runs out, kills the whole process tree;
//   - only the three pipes (stdin, stdout, stderr) are inherited, no other rudo handles;
//   - stdin, stdout and stderr are served by threads: nothing blocks if the child fills a pipe.
#include <windows.h>

#include <atomic>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

#include "runtime/process.hpp"

namespace rudo {
namespace {

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring w(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

Error failure(const std::string& what, DWORD code = GetLastError()) {
    Error e;
    e.msg = what + " (Windows error " + std::to_string(code) + ")";
    e.fatal = true;
    e.source = Error::Source::Process;
    return e;
}

struct Handle {
    HANDLE h = nullptr;
    Handle() = default;
    explicit Handle(HANDLE x) : h(x) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() { close(); }
    void close() {
        if (h && h != INVALID_HANDLE_VALUE) CloseHandle(h);
        h = nullptr;
    }
    HANDLE release() {
        HANDLE x = h;
        h = nullptr;
        return x;
    }
};

struct Pipe {
    Handle read, write;
};

// A pipe whose `child_end` is inheritable while the other end is not.
bool make_pipe(Pipe& p, bool child_reads) {
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    HANDLE r = nullptr, w = nullptr;
    if (!CreatePipe(&r, &w, &sa, 0)) return false;
    p.read.h = r;
    p.write.h = w;
    SetHandleInformation(child_reads ? p.write.h : p.read.h, HANDLE_FLAG_INHERIT, 0);
    return true;
}

class ProcessAttributeList {
public:
    bool init(std::vector<HANDLE>& handles) {
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        buf_.resize(size);
        list_ = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(buf_.data());
        if (!InitializeProcThreadAttributeList(list_, 1, 0, &size)) return false;
        inited_ = true;
        return UpdateProcThreadAttribute(list_, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles.data(), handles.size() * sizeof(HANDLE), nullptr, nullptr);
    }
    ~ProcessAttributeList() {
        if (inited_) DeleteProcThreadAttributeList(list_);
    }
    LPPROC_THREAD_ATTRIBUTE_LIST get() const { return list_; }

private:
    std::vector<char> buf_;
    LPPROC_THREAD_ATTRIBUTE_LIST list_ = nullptr;
    bool inited_ = false;
};

class WinRunner : public ProcessRunner {
public:
    Result<ProcessResult> run(const ProcessSpec& spec) override {
        using Clock = std::chrono::steady_clock;
        const auto started = Clock::now();

        const std::wstring program = widen(spec.program);
        if (program.empty()) return std::unexpected(failure("the program path is not valid", 0));

        // Command line: "program" arg1 arg2…, with the rules of CommandLineToArgvW.
        std::wstring cmd = widen(windows_command_line(spec.program, spec.args));
        cmd.push_back(L'\0');

        // Environment: only what the caller asked for. An empty block is two NULs in a row.
        std::wstring env;
        for (const auto& [k, v] : spec.env) env += widen(k) + L"=" + widen(v) + L'\0';
        env += L'\0';
        if (spec.env.empty()) env += L'\0';

        const std::wstring cwd = widen(spec.cwd);

        Pipe in, out, err;
        if (!make_pipe(in, true) || !make_pipe(out, false) || !make_pipe(err, false)) return std::unexpected(failure("could not create the pipes"));

        std::vector<HANDLE> inherited = {in.read.h, out.write.h, err.write.h};
        ProcessAttributeList attrs;
        if (!attrs.init(inherited)) return std::unexpected(failure("could not prepare handle inheritance"));

        STARTUPINFOEXW si{};
        si.StartupInfo.cb = sizeof si;
        si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        si.StartupInfo.hStdInput = in.read.h;
        si.StartupInfo.hStdOutput = out.write.h;
        si.StartupInfo.hStdError = err.write.h;
        si.lpAttributeList = attrs.get();

        // The Job: created before the process so that it is born inside.
        Handle job(CreateJobObjectW(nullptr, nullptr));
        if (!job.h) return std::unexpected(failure("could not create the Job Object"));
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION;
        if (!spec.trusted) limits.BasicLimitInformation.LimitFlags |= JOB_OBJECT_LIMIT_PROCESS_MEMORY;
        limits.ProcessMemoryLimit = spec.memory_limit;
        if (!SetInformationJobObject(job.h, JobObjectExtendedLimitInformation, &limits, sizeof limits)) {
            return std::unexpected(failure("could not set the limits of the Job Object"));
        }
        JOBOBJECT_BASIC_UI_RESTRICTIONS ui{};
        ui.UIRestrictionsClass = JOB_OBJECT_UILIMIT_DESKTOP | JOB_OBJECT_UILIMIT_EXITWINDOWS | JOB_OBJECT_UILIMIT_GLOBALATOMS |
                                 JOB_OBJECT_UILIMIT_HANDLES | JOB_OBJECT_UILIMIT_READCLIPBOARD | JOB_OBJECT_UILIMIT_WRITECLIPBOARD |
                                 JOB_OBJECT_UILIMIT_SYSTEMPARAMETERS | JOB_OBJECT_UILIMIT_DISPLAYSETTINGS;
        if (!spec.trusted) SetInformationJobObject(job.h, JobObjectBasicUIRestrictions, &ui, sizeof ui);

        PROCESS_INFORMATION pi{};
        const DWORD flags = EXTENDED_STARTUPINFO_PRESENT | CREATE_SUSPENDED | CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT;
        if (!CreateProcessW(program.c_str(), cmd.data(), nullptr, nullptr, TRUE, flags, spec.trusted ? nullptr : env.data(), cwd.empty() ? nullptr : cwd.c_str(),
                            &si.StartupInfo, &pi)) {
            return std::unexpected(failure("could not launch `" + spec.program + "`"));
        }
        Handle process(pi.hProcess), thread(pi.hThread);
        if (!AssignProcessToJobObject(job.h, process.h)) {
            const DWORD code = GetLastError();
            TerminateProcess(process.h, 1);
            return std::unexpected(failure("could not put the program in its Job Object", code));
        }
        ResumeThread(thread.h);

        // The child already has its ends: we close ours of those.
        in.read.close();
        out.write.close();
        err.write.close();

        std::atomic<bool> too_large{false};
        std::string out_data, err_data;
        const auto reader = [&](HANDLE h, std::string& sink, const std::function<void(std::string_view)>& on_output) {
            char buf[8192];
            DWORD n = 0;
            while (ReadFile(h, buf, sizeof buf, &n, nullptr) && n > 0) {
                if (on_output) on_output({buf, n});
                else if (sink.size() + n > spec.max_output) {
                    sink.append(buf, spec.max_output > sink.size() ? spec.max_output - sink.size() : 0);
                    too_large = true;  // keep reading (and discarding) until the child dies
                } else {
                    sink.append(buf, n);
                }
            }
        };
        std::thread t_out(reader, out.read.h, std::ref(out_data), spec.on_output);
        std::thread t_err(reader, err.read.h, std::ref(err_data), nullptr);
        std::thread t_in([&] {
            std::size_t off = 0;
            while (off < spec.stdin_data.size()) {
                DWORD written = 0;
                if (!WriteFile(in.write.h, spec.stdin_data.data() + off, static_cast<DWORD>(std::min<std::size_t>(spec.stdin_data.size() - off, 1u << 16)), &written, nullptr) ||
                    written == 0) {
                    break;  // the child closed its stdin or died
                }
                off += written;
            }
            in.write.close();
        });

        ProcessResult result;
        const auto deadline = started + std::chrono::milliseconds(spec.timeout_ms);
        for (;;) {
            if (WaitForSingleObject(process.h, 20) == WAIT_OBJECT_0) break;
            if (too_large) {
                result.end = ProcessResult::End::OutputTooLarge;
                break;
            }
            if (spec.should_stop && spec.should_stop()) {
                result.end = ProcessResult::End::Stopped;
                break;
            }
            if (spec.timeout_ms > 0 && Clock::now() >= deadline) {
                result.end = ProcessResult::End::TimedOut;
                break;
            }
        }
        // Whether it ended well or not, nothing of the process tree stays alive.
        TerminateJobObject(job.h, 1);
        WaitForSingleObject(process.h, 5000);
        t_in.join();
        t_out.join();
        t_err.join();
        if (too_large) result.end = ProcessResult::End::OutputTooLarge;

        DWORD code = 0;
        GetExitCodeProcess(process.h, &code);
        result.exit_code = static_cast<int>(code);
        result.out = std::move(out_data);
        result.err = std::move(err_data);
        result.seconds = std::chrono::duration<double>(Clock::now() - started).count();
        return result;
    }
};

}  // namespace

std::unique_ptr<ProcessRunner> make_native_runner() { return std::make_unique<WinRunner>(); }

}  // namespace rudo
