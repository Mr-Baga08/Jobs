// Run other programs, either once or as a helper that keeps answering.
#pragma once
#include "base.hpp"

namespace jobs {

struct Interrupted : std::exception {};  // the user pressed Ctrl-C, or the process was asked to stop
void watch_for_interrupts();
void stop_if_interrupted();  // throws Interrupted

struct Result {
    int exit_code;
    Text out, err;
};

// Run a program to its end. An empty environment means "the same as ours".
Result run(const Texts& command, View input = {}, const Texts& environment = {});
[[noreturn]] void replace_process(const Texts& command, const Texts& environment);  // become another program
Text find_program(View name);  // its full path, or "" if it is not installed

// A program that reads requests and writes answers until it is closed.
class Helper {
public:
    Helper(const Texts& command, const Texts& environment);
    ~Helper();
    Helper(const Helper&) = delete;
    void send(View request);
    Text read_line();
    Text read(size_t size);

private:
    void fill();
    int to_, from_, process_;
    Text buffer_;
    size_t used_ = 0;
};

}  // namespace jobs
