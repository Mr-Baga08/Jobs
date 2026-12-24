#include "gateway.hpp"

#include <algorithm>
#include <iostream>
#include <sstream>

#include "share.hpp"
#include "web.hpp"

namespace jobs {

static constexpr size_t LONGEST_COMMAND = 1000;

static Text variable(const char* name) {
    const char* value = getenv(name);
    return value ? value : "";
}

static void reply(const Text& status, const Text& text, const Text& header = "") {
    std::cout << "Status: " << status << "\r\nContent-Type: text/plain; charset=utf-8\r\nX-Content-Type-Options: nosniff\r\nCache-Control: no-store\r\n"
              << header << "\r\n" << text;
}

// Who sent a valid name and token, or "".
static Text signed_in(People& people) {
    const auto [name, token] = read_sign_in(variable("HTTP_AUTHORIZATION"));
    return people.has_token(name, token) ? name : "";
}

static Text sent_command() {
    Text text(LONGEST_COMMAND + 1, '\0');
    std::cin.read(text.data(), std::ssize(text));
    text.resize(static_cast<size_t>(std::cin.gcount()));
    if (text.size() > LONGEST_COMMAND) throw Error("this command is too long");
    return trim(text);
}

// Collects what is printed, because the status comes first in a reply and is only known at the end.
class Printed {
public:
    Printed() : terminal_(std::cout.rdbuf(output_.rdbuf())) {}
    ~Printed() { std::cout.rdbuf(terminal_); }
    Text text() const { return output_.str(); }

private:
    std::ostringstream output_;
    std::streambuf* terminal_;
};

static void run_for(const Text& person, const RunCommand& run) {
    if (!variable("HTTP_ORIGIN").empty()) return reply("403 Forbidden", "Not from a web page.\n");  // another site could have sent it
    Text status, text;
    try {
        Printed printed;
        status = run(person, sent_command()) == 0 ? "200 OK" : "422 Unprocessable Content";
        text = printed.text();
    } catch (const Error& problem) {
        status = "400 Bad Request";
        text = "jobs: " + Text(problem.what()) + "\n";
    }
    reply(status, text);
}

void answer_web_request(Checker& checker, People& people, const RunCommand& run) {
    const Text person = signed_in(people), path = variable("PATH_INFO");
    if (person.empty()) return reply("401 Unauthorized", "Sign in with your name and token.\n", "WWW-Authenticate: Basic realm=\"Jobs\"\r\n");
    if (path == "/") return reply("200 OK", "Signed in as " + person + ".\n");  // nginx asks this before it accepts an upload
    if (path == "/run" && variable("REQUEST_METHOD") == "POST") return run_for(person, run);
    const size_t end = path.find('/', 1);
    Text project = path.substr(std::min<size_t>(1, path.size()), end == Text::npos ? end : end - 1);
    if (project.ends_with(".git")) project.resize(project.size() - 4);
    try {
        serve_git_over_web(checker, person, project, end == Text::npos ? "" : path.substr(end + 1));
    } catch (const Error& problem) {
        reply("404 Not Found", Text(problem.what()) + "\n");
    }
}

}  // namespace jobs
