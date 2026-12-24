#include "manage.hpp"

#include <algorithm>
#include <cctype>
#include <iostream>

#include "backup.hpp"

#include "github.hpp"
#include "machine.hpp"
#include "plane.hpp"
#include "report.hpp"
#include "setup.hpp"
#include "zoho.hpp"

namespace jobs {

Exit register_project(const Session& session, const Arguments& arguments) {
    session.checker.register_project(arguments["PROJECT"], arguments["REPOSITORY"], arguments["--policy"]);
    session.checker.store().record({session.person.name, arguments["PROJECT"], "register", arguments["PROJECT"], ""});
    std::cout << "Registered " << arguments["PROJECT"] << "\n";
    return OK;
}

Exit unregister_project(const Session& session, const Arguments& arguments) {
    const Text name = session.checker.project(arguments["PROJECT"])["name"];
    session.checker.store().hide_project(name);
    session.checker.store().record({session.person.name, name, "unregister", name, ""});
    std::cout << "Removed " << name << " from Jobs. Its repository and history are kept; register it again to bring it back\n";
    return OK;
}

People people_of(Checker& checker) {
    return {checker.store(), home_folder() / ".ssh/authorized_keys", checker.home(), fs::read_symlink("/proc/self/exe")};
}

Exit allow(const Session& session, const Arguments& arguments) {
    people_of(session.checker).allow(arguments["PERSON"], read_file(arguments["PUBLIC_KEY_FILE"]));
    session.checker.store().record({session.person.name, "", "allow", arguments["PERSON"], ""});
    std::cout << arguments["PERSON"] << " can now sign in over SSH, with that key only\n";
    return OK;
}

Exit make_token(const Session& session, const Arguments& arguments) {
    std::cout << people_of(session.checker).new_token(arguments["PERSON"]) << "\n";
    session.checker.store().record({session.person.name, "", "token", arguments["PERSON"], ""});
    return OK;
}

Exit revoke(const Session& session, const Arguments& arguments) {
    people_of(session.checker).revoke(arguments["PERSON"]);
    session.checker.store().record({session.person.name, "", "revoke", arguments["PERSON"], ""});
    std::cout << arguments["PERSON"] << " can no longer sign in; their changes are kept\n";
    return OK;
}

Exit list_people(const Session& session, const Arguments&) {
    for (const Text& name : people_of(session.checker).names()) {
        Texts line = {name};
        append(line, session.checker.store().projects_of(name));
        std::cout << join(line, " ") << "\n";
    }
    return OK;
}

Exit grant(const Session& session, const Arguments& arguments) {
    const Text person = arguments["PERSON"], project = arguments["PROJECT"];
    people_of(session.checker).grant(person, project);
    session.checker.store().record({session.person.name, project, "grant", person, ""});
    std::cout << person << " can now use " << project << "\n";
    return OK;
}

Exit withdraw(const Session& session, const Arguments& arguments) {
    const Text person = arguments["PERSON"], project = arguments["PROJECT"];
    people_of(session.checker).withdraw(person, project);
    session.checker.store().record({session.person.name, project, "withdraw", person, ""});
    std::cout << person << " can no longer use " << project << "\n";
    return OK;
}

// Where the page that stays open writes its address, for `jobs page`.
static fs::path address_file(const Checker& checker) { return checker.home() / "page-address"; }

// The address under which a web server forwards the page, without a final slash, or "".
static Text public_address(const Checker& checker) {
    const fs::path file = checker.home() / "page-public-address";
    Text address = fs::exists(file) ? trim(read_file(file)) : "";
    while (address.ends_with('/')) address.pop_back();
    return address;
}

Exit show_page(const Session& session, const Arguments&) {
    if (session.person.administrator) throw Error("`jobs page` is for people who sign in; the administrator opens the page with its password");
    const fs::path file = address_file(session.checker);
    if (!fs::exists(file)) throw Error("the page is not open; ask the administrator to open it with jobs setup --listen ADDRESS --for ADDRESS");
    const Text secret = people_of(session.checker).new_link(session.person.name);
    const Text outside = public_address(session.checker);
    std::cout << (outside.empty() ? trim(read_file(file)) : outside + "/") << "sign-in/" << secret
              << "\nIt works for 12 hours. Do not forward it: whoever opens it is signed in as you.\n";
    return OK;
}

namespace {
// The address is there only while the page listens.
struct PublishedAddress {
    fs::path file;
    ~PublishedAddress() {
        std::error_code ignored;
        if (!file.empty()) fs::remove(file, ignored);
    }
};
}  // namespace

// The password of a page that stays open, made the first time. Only the Linux account that runs Jobs can read the file.
static Text page_password(const fs::path& file) {
    if (!fs::exists(file)) write_file(file, new_secret() + "\n");
    return trim(read_file(file));
}

// Start a sign-in with Zoho, or finish one: then the person gets a sign-in link, as with `jobs page`.
static OutsideSignIn zoho_sign_in(Checker& checker, People& people, const Text& action, const Text& cookie) {
    const auto zoho = read_zoho();
    const Text address = public_address(checker);
    if (!zoho || !address.starts_with("https://")) throw Error("signing in with Zoho is not set up");
    if (action == "auth/zoho") {
        const ZohoStart started = start_zoho(*zoho, address);
        return {started.location, started.cookie, ""};
    }
    const Text email = finish_zoho(*zoho, address, read_form(View(action).substr(action.find('?') + 1)), cookie);
    const Text person = people.person_with_email(email);
    checker.store().record({person, "", "sign-in", "zoho", email});
    return {"", "", people.new_link(person)};
}

Exit setup(const Session& session, const Arguments& arguments) {
    const Text port = arguments["--port"], visitor = arguments["--for"], listen = arguments["--listen"];
    if (port.size() > 5 || !std::ranges::all_of(port, [](unsigned char c) { return std::isdigit(c); })) throw UsageError("--port needs a number");
    if (listen.empty() != visitor.empty()) throw UsageError("--listen and --for belong together");
    Door door{std::stoi(port)};
    const fs::path secret = session.checker.home() / "page-password";
    People listed = people_of(session.checker);
    if (!visitor.empty())
        door = {door.port, listen, visitor, page_password(secret), [&](const Text& link) { return listed.person_of_link(link); },
                [&] { return public_address(session.checker); }, [] { return read_zoho().has_value(); },
                [&](const Text& action, const Text& cookie) { return zoho_sign_in(session.checker, listed, action, cookie); }};
    PublishedAddress published;
    Setup page(session.checker, listed, session.person.name);
    serve_page(door, [&](const Request& request) { return page.answer(request); }, [&](const Text& address) {
        if (!visitor.empty()) {
            published.file = address_file(session.checker);
            write_file(published.file, address + "\n");
            std::cout << "Open " << address << " on " << visitor << ". The password is in " << secret.string() << std::endl;
            return;
        }
        std::cout << "Open this address in a browser on this computer. Keep it to yourself: it lets anyone here change these settings.\n\n  "
                  << address << "\n\nFrom another computer, first run: ssh -L " << port << ":localhost:" << port << " " << session.person.name << "@"
                  << host_name() << "\nStop with Ctrl-C. The page also stops after half an hour without use." << std::endl;
    });
    return OK;
}

Exit show_in_plane(const Session& session, const Arguments& arguments) {
    Run run = session.checker.describe(run_number(arguments));
    Plane(home_folder() / ".config/jobs/plane.env").show(arguments["WORK_ITEM"], session.checker.unit(run.id), plane_comment(run, headline(run)));
    std::cout << arguments["WORK_ITEM"] << " now shows run " << run.id << ": " << headline(run) << "\n";
    return OK;
}

// How many backups a folder keeps. Zero would delete the backup just made, so it is refused.
static size_t backups_to_keep(const Arguments& arguments) {
    const Text keep = arguments["--keep"];
    if (keep.empty() || keep.size() > 6 || !std::ranges::all_of(keep, [](unsigned char c) { return std::isdigit(c); }) || std::stoul(keep) == 0)
        throw UsageError("--keep needs a number of at least 1");
    return std::stoul(keep);
}

Exit backup(const Session& session, const Arguments& arguments) {
    const Text destination = arguments["DESTINATION"];
    People people = people_of(session.checker);
    if (destination == "-") {
        backup_to_stdout(session.checker, people);
        session.checker.store().record({session.person.name, "", "backup", "standard output", ""});
        return OK;
    }
    const Text name = backup_to_folder(session.checker, people, destination, backups_to_keep(arguments));
    session.checker.store().record({session.person.name, "", "backup", name, ""});
    std::cout << "Wrote " << (fs::path(destination) / name).string() << "\n";
    return OK;
}

Exit restore(const Session& session, const Arguments& arguments) {
    People people = people_of(session.checker);
    restore_backup(session.checker, people, arguments["FILE"]);
    session.checker.store().record({session.person.name, "", "restore", arguments["FILE"], ""});
    std::cout << "Restored " << arguments["FILE"] << " into " << session.checker.home().string() << "\n";
    return OK;
}

Exit release_version(const Session& session, const Arguments& arguments) {
    const Text version = arguments["VERSION"], remote = arguments["--remote"];
    release(session.checker, session.person, arguments["PROJECT"], version, arguments["--target"], remote);
    std::cout << "Released " << arguments["--target"] << " as " << version << " to " << remote << "\n";
    return OK;
}

}  // namespace jobs
