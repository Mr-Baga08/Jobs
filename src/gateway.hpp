// Answer one HTTPS request from another computer. A web server starts `jobs web` for it, in the old and simple CGI way.
//
// Every request needs a person's name and token. Git finds each project under its name. Commands are sent as text to /run.
#pragma once
#include <functional>

#include "checker.hpp"
#include "people.hpp"

namespace jobs {

// Runs a command that a person typed. Its output goes to std::cout. Returns 0 if all is well.
using RunCommand = std::function<int(const Text& person, const Text& typed)>;

void answer_web_request(Checker& checker, People& people, const RunCommand& run);

}  // namespace jobs
