// What every command does: read its arguments, call the part that does the work, print the result.
#pragma once
#include "arguments.hpp"
#include "changes.hpp"
#include "people.hpp"

namespace jobs {

enum Exit { OK = 0, NOT_VERIFIED = 1, ERROR = 2, INTERRUPTED = 130 };

struct Session {
    Checker& checker;
    Person person;
};

struct Command {
    Text name, summary;
    Texts values;
    std::vector<Option> options;
    Exit (*run)(const Session&, const Arguments&);
    bool remote = false;  // may people who sign in over SSH use it?
};
extern const std::vector<Command> COMMANDS;

fs::path home_folder();
Text run_number(const Arguments& arguments);  // the RUN argument, after checking that it is a number
People people_of(Checker& checker);

}  // namespace jobs
