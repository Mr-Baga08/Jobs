#include "people.hpp"

#include <pwd.h>
#include <unistd.h>

#include <algorithm>
#include <set>

#include "process.hpp"

namespace jobs {

static bool only(View text, View more) {
    return !text.empty() && std::ranges::all_of(text, [&](unsigned char c) { return (c < 0x80 && std::isalnum(c)) || more.contains(static_cast<char>(c)); });
}

static Texts lines_of(const fs::path& file) {
    Text content = fs::exists(file) ? read_file(file) : "";
    if (content.ends_with('\n')) content.pop_back();
    return content.empty() ? Texts() : split(content, '\n');
}

static bool may_use(Store& store, const Text& person, const Text& project) {
    return store.has_access(person, project) && store.project(project);
}

void require_project(Store& store, const Text& person, const Text& project) {
    if (!may_use(store, person, project)) throw Error("project '" + project + "' is not registered");
}

void require_run(Store& store, const Text& person, const Text& number) {
    require_run_number(number);
    auto run = store.run(number);
    if (!run || !may_use(store, person, (*run)["project"])) throw Error("there is no run " + number);
}

void require_access(Store& store, const Text& person, const Arguments& arguments) {
    for (const char* value : {"PROJECT", "[PROJECT]"})
        if (arguments.has(value)) require_project(store, person, arguments[value]);
    if (arguments.has("RUN")) require_run(store, person, arguments["RUN"]);
}

People::People(Store& store, fs::path authorized_keys, const fs::path& home, const fs::path& program)
    : store_(store),
      file_(fs::weakly_canonical(authorized_keys)),
      start_("restrict,command=\"/usr/bin/env JOBS_HOME=" + home.string() + " "),
      program_(program.string()) {
    for (const Text& path : {home.string(), program_})  // a shell reads the command
        if (!only(path, "/._-+")) throw Error("signing in needs a path of plain letters and digits, not " + path);
}

void People::allow(const Text& name, const Text& public_key) {
    require_simple_name(name);
    Text key = trim(public_key);
    Texts parts = split(key, ' ');  // kind, key, and usually a comment
    if (key.contains('\n') || parts.size() < 2 || !only(parts[0], "-@.") || !only(parts[1], "+/=") ||
        run({"ssh-keygen", "-l", "-f", "-"}, key + "\n").exit_code != 0)
        throw Error("that is not a public SSH key; it is the one line in a file such as id_ed25519.pub");
    Texts lines = lines_of(file_);
    for (const Text& line : lines)
        if (line.contains(parts[1])) throw Error("this key is already in " + file_.string() + "; every person needs their own");
    lines.push_back(start_ + program_ + " serve " + name + "\" " + parts[0] + " " + parts[1]);
    replace(lines);
}

Text People::new_token(const Text& name) {
    require_simple_name(name);
    const Text token = new_secret();
    store_.save_token(name, sha256(token));
    return token;
}

bool People::has_token(const Text& name, const Text& token) {
    const Text digest = store_.token(name);
    return !digest.empty() && digest == sha256(token);
}

void People::revoke(const Text& name) {
    require_simple_name(name);
    Texts lines = lines_of(file_);
    const bool had_key = std::erase_if(lines, [&](const Text& line) { return name_in(line) == name; }) > 0;
    if (had_key) replace(lines);
    const bool had_email = std::ranges::contains(store_.people_with_emails(), name);
    store_.forget_person(name);
    if (!store_.remove_token(name) && !had_key && !had_email) throw Error("there is no person '" + name + "'");
}

// A name made from the address, such as anil-kumar for Anil.Kumar@example.com, unless somebody already has it.
static Text name_for(const Text& email, const Texts& taken) {
    Text name;
    for (char c : email.substr(0, email.find('@'))) {
        const char low = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (std::isalnum(static_cast<unsigned char>(low)) && static_cast<unsigned char>(low) < 0x80) name += low;
        else if (!name.empty() && name.back() != '-') name += '-';
    }
    while (name.ends_with('-')) name.pop_back();
    if (name.empty()) name = "person";
    Text free = name;
    for (int n = 2; std::ranges::contains(taken, free); ++n) free = name + "-" + std::to_string(n);
    return free;
}

Text People::person_with_email(const Text& email) {
    if (Text known = store_.person_with_email(email); !known.empty()) return known;
    Texts taken = names();  // a new person must never take over the changes of somebody else, nor the administrator's
    append(taken, store_.names_ever_used());
    const passwd* account = getpwuid(getuid());
    taken.push_back(account ? account->pw_name : "jobs");
    const Text name = name_for(email, taken);
    store_.add_email(email, name);
    return name;
}

Texts People::names() {
    const Texts with_token = store_.people_with_tokens(), with_email = store_.people_with_emails();
    std::set<Text> names(with_token.begin(), with_token.end());
    names.insert(with_email.begin(), with_email.end());
    for (const Text& line : lines_of(file_))
        if (Text name = name_in(line); !name.empty()) names.insert(name);
    return {names.begin(), names.end()};
}

std::vector<std::pair<Text, Text>> People::keys() {
    std::vector<std::pair<Text, Text>> found;
    for (const Text& line : lines_of(file_))
        if (Text name = name_in(line); !name.empty()) found.emplace_back(name, line.substr(line.find("\" ") + 2));
    return found;
}

void People::grant(const Text& name, const Text& project) {
    const Texts known = names();
    if (std::ranges::find(known, name) == known.end()) throw Error("there is no person '" + name + "'; add them first");
    if (!store_.project(project)) throw Error("project '" + project + "' is not registered");
    store_.grant(name, project);
}

void People::withdraw(const Text& name, const Text& project) {
    if (!store_.withdraw(name, project)) throw Error(name + " has no access to " + project);
}

Text People::new_link(const Text& name) {
    const Text secret = new_secret();
    store_.save_link(sha256(secret), name);
    return secret;
}

Text People::person_of_link(const Text& secret) { return store_.link_person(sha256(secret)); }

Text People::name_in(View line) const {
    const View verb = " serve ";
    const size_t end = line.find("\" "), before = line.substr(0, end).rfind(verb);
    if (!line.starts_with(start_) || end == View::npos || before == View::npos) return "";
    return Text(line.substr(before + verb.size(), end - before - verb.size()));
}

void People::replace(const Texts& lines) const {
    fs::create_directories(file_.parent_path());
    const fs::path fresh = file_.string() + ".jobs-new";
    write_file(fresh, lines.empty() ? "" : join(lines, "\n") + "\n");
    fs::rename(fresh, file_);  // at once, so nobody is ever locked out by half a file
}

}  // namespace jobs
