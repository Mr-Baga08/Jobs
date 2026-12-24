#include "process.hpp"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstring>

namespace jobs {

static volatile sig_atomic_t interrupted = 0;

void watch_for_interrupts() {
    struct sigaction action = {};
    action.sa_handler = [](int) { interrupted = 1; };  // no SA_RESTART, so waiting calls return at once
    sigaction(SIGINT, &action, nullptr);
    sigaction(SIGTERM, &action, nullptr);
    signal(SIGPIPE, SIG_IGN);
}

void stop_if_interrupted() {
    if (interrupted) {
        interrupted = 0;  // so that cleaning up can run programs again
        throw Interrupted();
    }
}

namespace {
struct Pipe {
    int read_end, write_end;
    Pipe() {
        int ends[2];
        if (pipe2(ends, O_CLOEXEC)) throw Error("cannot create a pipe");
        read_end = ends[0], write_end = ends[1];
    }
};
}  // namespace

static std::vector<char*> pointers(const Texts& texts) {
    std::vector<char*> list;
    for (const Text& text : texts) list.push_back(const_cast<char*>(text.c_str()));
    list.push_back(nullptr);
    return list;
}

static int start(const Texts& command, const Texts& environment, int in, int out, int err) {
    posix_spawn_file_actions_t files;
    posix_spawn_file_actions_init(&files);
    posix_spawn_file_actions_adddup2(&files, in, 0);
    posix_spawn_file_actions_adddup2(&files, out, 1);
    if (err >= 0) posix_spawn_file_actions_adddup2(&files, err, 2);
    auto arguments = pointers(command), variables = pointers(environment);
    int process, problem = posix_spawnp(&process, arguments[0], &files, nullptr, arguments.data(),
                                        environment.empty() ? environ : variables.data());
    posix_spawn_file_actions_destroy(&files);
    if (problem) throw Error("cannot run " + command[0] + ": " + std::strerror(problem));
    return process;
}

static int wait_for(int process) {
    int status = 0;
    while (waitpid(process, &status, 0) < 0 && errno == EINTR) {}
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}

// Feed the input and collect both outputs at the same time, so that no side waits for the other for ever.
static void exchange(int in, View input, int out, Text& output, int err, Text& errors) {
    fcntl(in, F_SETFL, O_NONBLOCK);
    char chunk[65536];
    pollfd waiting[3] = {{out, POLLIN, 0}, {err, POLLIN, 0}, {in, POLLOUT, 0}};
    auto finish = [](pollfd& end) { close(end.fd), end.fd = -1; };
    if (input.empty()) finish(waiting[2]);
    while (waiting[0].fd >= 0 || waiting[1].fd >= 0) {
        if (poll(waiting, 3, -1) < 0) {
            if (!interrupted) continue;
            for (pollfd& end : waiting)
                if (end.fd >= 0) finish(end);
            return;
        }
        for (int i : {0, 1}) {
            if (waiting[i].fd < 0 || !waiting[i].revents) continue;
            ssize_t size = ::read(waiting[i].fd, chunk, sizeof chunk);
            if (size > 0) (i ? errors : output).append(chunk, static_cast<size_t>(size));
            if (size == 0) finish(waiting[i]);
        }
        if (waiting[2].fd >= 0 && waiting[2].revents) {
            ssize_t size = ::write(waiting[2].fd, input.data(), input.size());
            if (size > 0) input.remove_prefix(static_cast<size_t>(size));
            if (input.empty() || (size < 0 && errno != EAGAIN)) finish(waiting[2]);
        }
    }
    if (waiting[2].fd >= 0) finish(waiting[2]);
}

Result run(const Texts& command, View input, const Texts& environment) {
    stop_if_interrupted();
    Pipe in, out, err;
    int process = start(command, environment, in.read_end, out.write_end, err.write_end);
    close(in.read_end), close(out.write_end), close(err.write_end);
    Result result;
    exchange(in.write_end, input, out.read_end, result.out, err.read_end, result.err);
    if (interrupted) kill(process, SIGTERM);
    result.exit_code = wait_for(process);
    stop_if_interrupted();
    return result;
}

void replace_process(const Texts& command, const Texts& environment) {
    signal(SIGPIPE, SIG_DFL);  // the one signal setting that another program would inherit
    auto arguments = pointers(command), variables = pointers(environment);
    execvpe(arguments[0], arguments.data(), variables.data());
    throw Error("cannot run " + command[0] + ": " + std::strerror(errno));
}

Text find_program(View name) {
    const char* path = getenv("PATH");
    for (const Text& folder : split(path ? path : "/usr/bin:/bin", ':')) {
        Text candidate = folder + "/" + Text(name);
        if (access(candidate.c_str(), X_OK) == 0) return candidate;
    }
    return "";
}

Helper::Helper(const Texts& command, const Texts& environment) {
    Pipe in, out;
    process_ = start(command, environment, in.read_end, out.write_end, -1);
    close(in.read_end), close(out.write_end);
    to_ = in.write_end, from_ = out.read_end;
}

Helper::~Helper() {
    close(to_), close(from_);
    wait_for(process_);
}

void Helper::send(View request) {
    while (!request.empty()) {
        ssize_t size = ::write(to_, request.data(), request.size());
        if (size > 0) request.remove_prefix(static_cast<size_t>(size));
        else if (errno != EINTR) throw Error("a helper program stopped unexpectedly");
        stop_if_interrupted();
    }
}

void Helper::fill() {
    if (used_ > 0) buffer_.erase(0, used_), used_ = 0;
    size_t before = buffer_.size();
    buffer_.resize(before + 65536);
    ssize_t size = ::read(from_, buffer_.data() + before, 65536);
    buffer_.resize(before + static_cast<size_t>(std::max<ssize_t>(size, 0)));
    stop_if_interrupted();
    if (size == 0) throw Error("a helper program stopped unexpectedly");
}

Text Helper::read_line() {
    size_t end;
    while ((end = buffer_.find('\n', used_)) == Text::npos) fill();
    Text line = buffer_.substr(used_, end - used_);
    used_ = end + 1;
    return line;
}

Text Helper::read(size_t size) {
    while (buffer_.size() - used_ < size) fill();
    Text content = buffer_.substr(used_, size);
    used_ += size;
    return content;
}

}  // namespace jobs
