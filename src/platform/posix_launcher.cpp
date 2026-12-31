#include <fcntl.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

#include "core/messages.hpp"
#include "platform/process.hpp"
#include "platform/system.hpp"

namespace memscope {
namespace {

std::uint64_t maxRssBytes(const rusage& usage) {
#ifdef __APPLE__
    return static_cast<std::uint64_t>(usage.ru_maxrss);
#else
    return static_cast<std::uint64_t>(usage.ru_maxrss) * 1024;
#endif
}

std::vector<char*> toArgv(const std::vector<std::string>& command) {
    std::vector<char*> argv;
    for (const auto& arg : command) argv.push_back(const_cast<char*>(arg.c_str()));
    argv.push_back(nullptr);
    return argv;
}

class PosixProcess final : public IProcess {
public:
    explicit PosixProcess(pid_t pid) : pid_(pid) {}
    ~PosixProcess() override {
        if (exit_) return;
        ::kill(pid_, SIGKILL);
        ::waitpid(pid_, nullptr, 0);
    }

    Pid pid() const override { return pid_; }

    std::optional<ExitInfo> poll() override {
        if (exit_) return exit_;
        int status = 0;
        rusage usage{};
        const pid_t result = ::wait4(pid_, &status, WNOHANG, &usage);
        if (result == 0 || (result < 0 && errno == EINTR)) return std::nullopt;
        ExitInfo info;
        if (result == pid_) {
            info.code = WIFSIGNALED(status) ? 128 + WTERMSIG(status) : WEXITSTATUS(status);
            // Drop the peak value inherited from us through fork.
            const std::uint64_t peak = maxRssBytes(usage);
            info.peakRss = peak > ownPeakRss() ? peak : 0;
        }
        exit_ = info;
        return exit_;
    }

    void terminate() override {
        if (!exit_) ::kill(pid_, SIGTERM);
    }
    void kill() override {
        if (!exit_) ::kill(pid_, SIGKILL);
    }

private:
    pid_t pid_;
    std::optional<ExitInfo> exit_;
};

class PosixLauncher final : public IProcessLauncher {
public:
    std::unique_ptr<IProcess> launch(const LaunchSpec& spec) const override {
        auto argv = toArgv(spec.command);
        int errorPipe[2];
        if (::pipe(errorPipe) != 0) throw std::runtime_error(t("cannot create a pipe"));
        ::fcntl(errorPipe[1], F_SETFD, FD_CLOEXEC);

        const pid_t pid = ::fork();
        if (pid < 0) throw std::runtime_error(t("cannot create a process"));
        if (pid == 0) {
            ::close(errorPipe[0]);
            runChild(spec, argv.data(), errorPipe[1]);
        }

        ::close(errorPipe[1]);
        int error = 0;
        const ssize_t got = ::read(errorPipe[0], &error, sizeof error);
        ::close(errorPipe[0]);
        if (got > 0) {
            ::waitpid(pid, nullptr, 0);
            throw std::runtime_error(t("cannot run {} ({})", {spec.command[0], std::strerror(error)}));
        }
        return std::make_unique<PosixProcess>(pid);
    }

private:
    [[noreturn]] static void runChild(const LaunchSpec& spec, char** argv, int errorFd) {
        ::signal(SIGINT, SIG_DFL);
        ::signal(SIGTERM, SIG_DFL);
        if (!spec.outputFile.empty()) {
            const int fd = ::open(spec.outputFile.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
            if (fd >= 0) {
                ::dup2(fd, STDOUT_FILENO);
                ::dup2(fd, STDERR_FILENO);
                ::close(fd);
            }
        }
        for (const auto& [key, value] : spec.environment) ::setenv(key.c_str(), value.c_str(), 1);
        ::execvp(argv[0], argv);
        const int error = errno;
        // Not in PATH: try the current folder, so "./" is optional.
        if (error == ENOENT && spec.command[0].find('/') == std::string::npos)
            ::execv(("./" + spec.command[0]).c_str(), argv);
        [[maybe_unused]] const ssize_t ignored = ::write(errorFd, &error, sizeof error);
        ::_exit(127);
    }
};

}  // namespace

std::unique_ptr<IProcessLauncher> makeProcessLauncher() { return std::make_unique<PosixLauncher>(); }

std::uint64_t ownPeakRss() {
    rusage usage{};
    ::getrusage(RUSAGE_SELF, &usage);
    return maxRssBytes(usage);
}

std::vector<std::string> captureLines(const std::vector<std::string>& command) {
    // No shell involved; arguments are passed as is.
    auto argv = toArgv(command);
    int out[2];
    if (::pipe(out) != 0) return {};
    const pid_t pid = ::fork();
    if (pid < 0) {
        ::close(out[0]);
        ::close(out[1]);
        return {};
    }
    if (pid == 0) {
        ::dup2(out[1], STDOUT_FILENO);
        ::close(out[0]);
        ::close(out[1]);
        const int null = ::open("/dev/null", O_WRONLY);
        if (null >= 0) ::dup2(null, STDERR_FILENO);
        ::execvp(argv[0], argv.data());
        ::_exit(127);
    }
    ::close(out[1]);

    std::string text;
    char buffer[4096];
    for (;;) {
        const ssize_t n = ::read(out[0], buffer, sizeof buffer);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        text.append(buffer, static_cast<std::size_t>(n));
    }
    ::close(out[0]);
    ::waitpid(pid, nullptr, 0);

    std::vector<std::string> lines;
    std::size_t begin = 0;
    while (begin < text.size()) {
        std::size_t end = text.find('\n', begin);
        if (end == std::string::npos) end = text.size();
        lines.push_back(text.substr(begin, end - begin));
        begin = end + 1;
    }
    return lines;
}

}  // namespace memscope
