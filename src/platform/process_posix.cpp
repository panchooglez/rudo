// process_posix.cpp · launches programs on Linux and macOS. Equivalent to process_win.cpp:
//   - execve with the exact path (it does not search the PATH) and arguments as a list, never through a shell;
//   - environment with only what the caller asks for, and its own working folder;
//   - the child leads its own process group: when it ends or runs out of time the group is killed. On Linux,
//     so is whatever left the group (setsid);
//   - memory limit (RLIMIT_DATA; macOS does not apply it);
//   - it only inherits stdin, stdout and stderr.
#include <fcntl.h>
#include <poll.h>
#ifdef __linux__
#include <dirent.h>
#include <sys/prctl.h>
#endif
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "runtime/process.hpp"

extern char** environ;

namespace rudo {
namespace {

Error failure(const std::string& what, int code = errno) {
    Error e;
    e.msg = what + ": " + std::strerror(code);
    e.fatal = true;
    e.source = Error::Source::Process;
    return e;
}

struct Fd {
    int n = -1;
    Fd() = default;
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    ~Fd() { close(); }
    void close() {
        if (n >= 0) ::close(n);
        n = -1;
    }
};

struct Pipe {
    Fd read, write;
    bool open() {
        int fds[2];
        if (::pipe(fds) != 0) return false;
        read.n = fds[0];
        write.n = fds[1];
        ::fcntl(fds[0], F_SETFD, FD_CLOEXEC);
        ::fcntl(fds[1], F_SETFD, FD_CLOEXEC);
        return true;
    }
};

#ifdef __linux__
// The processes whose parent is this one.
std::vector<pid_t> children() {
    std::vector<pid_t> found;
    siginfo_t info{};
    if (::waitid(P_ALL, 0, &info, WEXITED | WNOHANG | WNOWAIT) != 0) return found;  // none: the usual case, without reading /proc
    DIR* const proc = ::opendir("/proc");
    if (!proc) return found;
    while (const dirent* const entry = ::readdir(proc)) {
        const auto pid = static_cast<pid_t>(std::atoi(entry->d_name));
        if (pid <= 0) continue;
        std::FILE* const stat = std::fopen(("/proc/" + std::string(entry->d_name) + "/stat").c_str(), "re");
        if (!stat) continue;  // it has just ended
        char line[512]{};
        const std::size_t size = std::fread(line, 1, sizeof line - 1, stat);
        std::fclose(stat);
        // "pid (name) state parent …": the name can have spaces and parentheses.
        const std::size_t name_end = std::string_view(line, size).rfind(')');
        int parent = 0;
        if (name_end != std::string_view::npos && std::sscanf(line + name_end + 1, " %*c %d", &parent) == 1 && parent == ::getpid()) found.push_back(pid);
    }
    ::closedir(proc);
    return found;
}
#endif

// A program can start others in a new session (setsid), where killing its group does not reach them. On Linux,
// once it has ended they become children of rudo, which kills them. Those that were already there are left alone.
class Strays {
public:
#ifdef __linux__
    Strays() {
        ::prctl(PR_SET_CHILD_SUBREAPER, 1);
        before_ = children();
    }
    void kill() const {
        for (bool any = true; any;) {  // killing one can leave its own children here
            any = false;
            for (const pid_t pid : children()) {
                if (std::ranges::contains(before_, pid)) continue;
                if (::kill(pid, SIGKILL) == 0 && ::waitpid(pid, nullptr, 0) == pid) any = true;
            }
        }
    }

private:
    std::vector<pid_t> before_;
#else
    void kill() const {}
#endif
};

class PosixRunner : public ProcessRunner {
public:
    Result<ProcessResult> run(const ProcessSpec& spec) override {
        using Clock = std::chrono::steady_clock;
        const auto started = Clock::now();
        ::signal(SIGPIPE, SIG_IGN);  // a child that closes its stdin must not kill rudo

        // Everything the child needs is built BEFORE fork: no memory is allocated between fork and execve.
        std::vector<std::string> args{spec.program};
        args.insert(args.end(), spec.args.begin(), spec.args.end());
        std::vector<std::string> env;
        for (const auto& [k, v] : spec.env) env.push_back(k + "=" + v);
        std::vector<char*> argv, envp;
        for (std::string& a : args) argv.push_back(a.data());
        for (std::string& e : env) envp.push_back(e.data());
        argv.push_back(nullptr);
        envp.push_back(nullptr);

        Pipe in, out, err, exec_error;
        if (!in.open() || !out.open() || !err.open() || !exec_error.open()) return std::unexpected(failure("could not create the pipes"));

        std::optional<Strays> strays;
        if (!spec.trusted) strays.emplace();
        const pid_t pid = ::fork();
        if (pid < 0) return std::unexpected(failure("could not create the process"));
        if (pid == 0) {
            ::setpgid(0, 0);
            ::signal(SIGPIPE, SIG_DFL);
#ifdef __linux__
            ::prctl(PR_SET_PDEATHSIG, SIGKILL);  // if rudo is killed, its programs do not stay behind
#endif
            const rlimit memory{spec.memory_limit, spec.memory_limit};
            if (!spec.trusted) ::setrlimit(RLIMIT_DATA, &memory);
            if (::dup2(in.read.n, 0) >= 0 && ::dup2(out.write.n, 1) >= 0 && ::dup2(err.write.n, 2) >= 0 &&
                (spec.cwd.empty() || ::chdir(spec.cwd.c_str()) == 0)) {
                ::execve(argv[0], argv.data(), spec.trusted ? environ : envp.data());
            }
            const int code = errno;
            [[maybe_unused]] const auto n = ::write(exec_error.write.n, &code, sizeof code);
            ::_exit(127);
        }
        ::setpgid(pid, pid);  // from the parent too: it must not depend on who gets there first
        in.read.close();
        out.write.close();
        err.write.close();
        exec_error.write.close();

        int code = 0;
        if (::read(exec_error.read.n, &code, sizeof code) == static_cast<ssize_t>(sizeof code)) {
            ::waitpid(pid, nullptr, 0);
            return std::unexpected(failure("could not launch `" + spec.program + "`", code));
        }

        ::fcntl(in.write.n, F_SETFL, O_NONBLOCK);
        std::size_t written = 0;
        if (spec.stdin_data.empty()) in.write.close();

        ProcessResult result;
        bool too_large = false, exited = false;
        int status = 0;
        const auto deadline = started + std::chrono::milliseconds(spec.timeout_ms);
        auto drain_until = deadline;

        const auto read_into = [&](Fd& fd, std::string& sink, const std::function<void(std::string_view)>& on_output) {
            char buf[8192];
            const ssize_t n = ::read(fd.n, buf, sizeof buf);
            if (n <= 0) {
                if (n == 0 || errno != EINTR) fd.close();
                return;
            }
            if (on_output) return on_output({buf, static_cast<std::size_t>(n)});
            const std::size_t room = spec.max_output > sink.size() ? spec.max_output - sink.size() : 0;
            sink.append(buf, std::min(room, static_cast<std::size_t>(n)));
            if (static_cast<std::size_t>(n) > room) too_large = true;
        };

        while (!exited || out.read.n >= 0 || err.read.n >= 0) {
            pollfd fds[3] = {{out.read.n, POLLIN, 0}, {err.read.n, POLLIN, 0}, {in.write.n, POLLOUT, 0}};
            ::poll(fds, 3, 20);  // already closed descriptors (-1) are ignored
            if (fds[0].revents) read_into(out.read, result.out, spec.on_output);
            if (fds[1].revents) read_into(err.read, result.err, nullptr);
            if (fds[2].revents) {
                const ssize_t n = ::write(in.write.n, spec.stdin_data.data() + written, std::min<std::size_t>(spec.stdin_data.size() - written, 1u << 16));
                if (n > 0) written += static_cast<std::size_t>(n);
                if ((n < 0 && errno != EAGAIN && errno != EINTR) || written >= spec.stdin_data.size()) in.write.close();
            }
            if (!exited && ::waitpid(pid, &status, WNOHANG) == pid) {
                exited = true;
                ::kill(-pid, SIGKILL);  // its grandchildren neither survive nor hold the pipes
                if (strays) strays->kill();
                drain_until = Clock::now() + std::chrono::seconds(1);
            }
            if (too_large) break;
            if (!exited && spec.should_stop && spec.should_stop()) {
                result.end = ProcessResult::End::Stopped;
                break;
            }
            if (!exited && spec.timeout_ms > 0 && Clock::now() >= deadline) {
                result.end = ProcessResult::End::TimedOut;
                break;
            }
            if (exited && Clock::now() >= drain_until) break;
        }
        ::kill(-pid, SIGKILL);
        if (!exited) {
            ::waitpid(pid, &status, 0);
            if (strays) strays->kill();
        }

        if (too_large) result.end = ProcessResult::End::OutputTooLarge;
        result.exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
        result.seconds = std::chrono::duration<double>(Clock::now() - started).count();
        return result;
    }
};

}  // namespace

std::unique_ptr<ProcessRunner> make_native_runner() { return std::make_unique<PosixRunner>(); }

}  // namespace rudo
