// Command line: find out who is asking and what for, then run that command.
#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <iostream>

#include "automatic.hpp"
#include "commands.hpp"
#include "gateway.hpp"
#include "process.hpp"
#include "share.hpp"

namespace jobs {

static Text usage(const Command& command) {
    Text text = "jobs " + command.name;
    for (const Text& value : command.values) text += " " + value;
    for (const Option& option : command.options) {
        Text shown = option.name + (option.placeholder.empty() ? "" : " " + option.placeholder);
        text += option.required ? " " + shown : " [" + shown + "]";
    }
    return text;
}

static void print_help(const Person& person) {
    std::cout << "Let many agents and people change one repository safely.\n\n";
    for (const Command& command : COMMANDS)
        if (person.administrator || command.remote) std::cout << usage(command) << "\n    " << command.summary << "\n";
}

static int run_command(const Texts& words, const Session& session) {
    if (words.empty() || std::ranges::any_of(words, [](const Text& word) { return word == "-h" || word == "--help"; }) || words[0] == "help") {
        print_help(session.person);
        return words.empty() ? ERROR : OK;
    }
    auto command = std::ranges::find(COMMANDS, words[0], &Command::name);
    if (command == COMMANDS.end()) throw Error("there is no command '" + words[0] + "'; see jobs --help");
    if (!session.person.administrator && !command->remote) throw Error("only the administrator can use '" + words[0] + "'");
    try {
        const Arguments arguments({words.begin() + 1, words.end()}, command->values, command->options);
        if (!session.person.administrator) require_access(session.checker.store(), session.person.name, arguments);
        return command->run(session, arguments);
    } catch (const UsageError& problem) {
        throw Error(Text(problem.what()) + "\nusage: " + usage(*command));
    }
}

// What a person on another computer typed, as words. Nothing in it ever reaches a shell.
static Texts words_of(const Text& typed) {
    Texts words;
    for (Text word : split(typed, ' ')) {
        if (word.size() > 1 && word.starts_with('\'') && word.ends_with('\'')) word = word.substr(1, word.size() - 2);  // Git adds these
        if (!word.empty()) words.push_back(word);
    }
    return words;
}

static int start(const Texts& words) {
    const char* chosen = getenv("JOBS_HOME");
    Checker checker(chosen && *chosen ? fs::path(chosen) : home_folder() / ".local/share/jobs");
    if (words.size() == 2 && words[0] == "serve") {  // SSH starts this for somebody who signed in
        const char* typed = getenv("SSH_ORIGINAL_COMMAND");
        Texts request = words_of(typed ? typed : "");
        if (is_git_request(request)) serve_git(checker, words[1], request);
        return run_command(request, {checker, {words[1], false}});
    }
    if (words == Texts{"receive"}) {  // Git starts this when somebody pushes
        receive(checker);
        return OK;
    }
    if (words.size() == 3 && words[0] == "test") {  // systemd starts this after somebody submitted
        test_now(checker, words[1], words[2]);
        return OK;
    }
    if (words == Texts{"web"}) {  // a web server starts this for each request
        People people = people_of(checker);
        answer_web_request(checker, people, [&](const Text& person, const Text& typed) { return run_command(words_of(typed), {checker, {person, false}}); });
        return OK;
    }
    const passwd* user = getpwuid(getuid());
    return run_command(words, {checker, {user ? user->pw_name : "administrator"}});
}

}  // namespace jobs

int main(int count, char** words) {
    using namespace jobs;
    umask(077);
    watch_for_interrupts();
    setenv("XDG_RUNTIME_DIR", ("/run/user/" + std::to_string(getuid())).c_str(), false);  // missing under some web and SSH servers
    try {
        return start({words + 1, words + count});
    } catch (const Interrupted&) {
        std::cerr << "jobs: cancelled\n";
        return INTERRUPTED;
    } catch (const std::exception& problem) {
        std::cerr << "jobs: " << problem.what() << "\n";
        return ERROR;
    }
}
