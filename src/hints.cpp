#include "hints.hpp"

#include <pwd.h>
#include <unistd.h>

#include "commands.hpp"
#include "connect.hpp"
#include "machine.hpp"
#include "people.hpp"
#include "web.hpp"

namespace jobs {

Text ssh_address(Checker& checker) {
    const passwd* account = getpwuid(getuid());
    const fs::path file = checker.home() / "page-address";
    const Text page = fs::exists(file) ? trim(read_file(file)) : "";
    const Text host = page.starts_with("http://") ? page.substr(7, page.find_first_of(":/", 7) - 7) : host_name();
    return Text(account ? account->pw_name : "jobs") + "@" + host;
}

// Commands to copy, one on each line.
static Text commands(const Texts& lines) {
    Text html;
    for (const Text& line : lines) html += as_html(line) + "\n";
    return "<pre class=\"command\" tabindex=\"0\" aria-label=\"Commands\"><code>" + html + "</code></pre>\n";
}

static Text button(const Text& action, const Text& words) {
    return "<form method=\"post\" action=\"" + as_html(action) + "\"><button>" + as_html(words) + "</button></form>\n";
}

Text getting_started(Checker& checker, const Text& project) {
    const Text server = ssh_address(checker), outside = page_root(checker);
    Text html = "<details><summary>Get the code and offer a change</summary>\n<p>Copy the project, work on a branch named after your work "
                "item, and push it. Jobs tests it within a minute.</p>\n" +
                commands({"git clone " + server + ":" + project, "cd " + project, "git switch -c changes/proj-12-short-name",
                          "git commit -am \"What you changed\"", "git push -u origin changes/proj-12-short-name"});
    if (outside.starts_with("https://"))
        html += "<p>From outside the office, clone <code>" + as_html(outside + project) + "</code> instead, with your name and token.</p>\n";
    return html + "<p>See where your changes stand:</p>\n" + commands({"ssh " + server + " changes " + project}) + "</details>\n";
}

// What the state asks for, in words.
static Text advice(const ListedChange& change, bool mine) {
    const Text state = state_of(change);
    if (state == "in progress") return "Push it to have it tested.";
    if (state == "submitted") return "It is being tested. This page shows the result when you open it again.";
    if (state == "included") return mine ? "It passed. Send the address of this page to a colleague, who reviews and approves it." : "It passed. Read the difference below, then approve it if it is right.";
    if (state == "landed") return "It is in " + change.target + ". Nothing more to do.";
    if (state == "failed") return mine ? "A check failed. Open the run named under Reason, fix it and push again." : "A check failed, so it waits for its owner.";
    if (state == "held") return "It changes a PLC safety program, so a qualified person must review it.";
    if (state == "conflict") return mine ? "Somebody changed the same place. Bring in their version, keep what both need, and push again." : "It waits for its owner to resolve a conflict.";
    return mine ? "It could not be tested: see Reason. Tell the administrator if it stays like this." : "It could not be tested yet.";
}

Text next_step(Checker& checker, const Text& project, const ListedChange& change, bool mine, const Text& action) {
    const Text server = ssh_address(checker), branch = "changes/" + change.name, state = state_of(change);
    Text html = "<h2>Next step</h2>\n<p>" + as_html(advice(change, mine)) + "</p>\n";
    if (mine && state == "conflict")
        html += commands({"ssh " + server + " update " + project + " " + change.name, "git pull --ff-only",
                          "# fix the files between <<<<<<< and >>>>>>>, then:", "git commit -am \"Keep both\"", "git push"});
    if (mine && state == "in progress") html += commands({"git push -u origin " + branch});
    if (!mine && state == "included") html += "<p>Or with a command:</p>\n" + commands({"ssh " + server + " approve " + project + " " + change.name + " " + change.submitted});
    if (mine && state != "landed")
        html += "<details><summary>Drop this change</summary>\n<p>Jobs forgets it. Its last version is kept.</p>\n" + button(action + "/drop", "Drop " + change.name) +
                commands({"git push origin --delete " + branch}) + "</details>\n";
    return html;
}

Text build_it(Checker& checker, const Run& run) {
    if (!run.verified || !checker.repository(run.project).has_run(run.id)) return "";
    return "<h2>Build it yourself</h2>\n<p>These are exactly the files Jobs tested, with every change combined. Open them in your PLC or "
           "Ignition tool to build or try them. Nobody can push to this branch; Jobs keeps the latest 30.</p>\n" +
           commands({"git fetch origin runs/" + run.id, "git switch --detach FETCH_HEAD"});
}

Text account_box(Checker& checker, const Text& person) {
    const Text server = ssh_address(checker);
    return "<h2>Your access</h2>\n<form class=\"fields\" method=\"post\" action=\"account/key\">\n<label for=\"key\">SSH key</label>"
           "<textarea id=\"key\" name=\"key\" rows=\"3\" spellcheck=\"false\" required aria-describedby=\"key-note\"></textarea>\n"
           "<small id=\"key-note\">Paste the line that <code>cat ~/.ssh/id_ed25519.pub</code> prints, on macOS, Linux or Windows PowerShell. "
           "No key yet? Run <code>ssh-keygen -t ed25519</code> first. Then Git works with <code>" + as_html(server) + "</code>.</small>\n"
           "<button>Add key</button></form>\n<p>For Git over HTTPS instead, make a token. It is shown once, and replaces your earlier one.</p>\n" +
           button("account/token", "Make a token") + "<p>Signed in as " + as_html(person) + ".</p>\n";
}

Text change_account(Checker& checker, const Text& person, const Text& what, const std::map<Text, Text>& form) {
    People people = people_of(checker);
    if (what == "key") {
        auto key = form.find("key");
        people.allow(person, key == form.end() ? "" : key->second);
        checker.store().record({person, "", "allow", person, "own key"});
        return "Your key is added. Git and commands over SSH now work from that computer.";
    }
    if (what == "token") {
        const Text token = people.new_token(person);
        checker.store().record({person, "", "token", person, "own token"});
        return "Your token, shown only now: " + token + "\nUse it as the password for Git over HTTPS, with your name " + person + ".";
    }
    throw Error("there is no such button");
}

// A patch with a quiet background on the lines it adds and removes. The signs stay, so nothing depends on colour.
Text patch_html(const Text& patch) {
    Text html = "<pre tabindex=\"0\" aria-label=\"Difference\">";
    bool in_header = false;  // the lines before the first @@ of a file are not changes
    for (const Text& line : split(patch, '\n')) {
        if (line.starts_with("diff --git")) in_header = true;
        else if (line.starts_with("@@")) in_header = false;
        const bool added = !in_header && line.starts_with('+'), removed = !in_header && line.starts_with('-');
        html += Text("<span") + (added ? " class=\"added\"" : removed ? " class=\"removed\"" : "") + ">" + as_html(line) + "\n</span>";
    }
    return html + "</pre>\n";
}

Text review_forms(const Text& action, const Text& version, const Text& typed, bool mine) {
    const Text approve = mine ? "<p>Somebody else must approve this change, because it is yours.</p>\n" : "<form method=\"post\" action=\"" + as_html(action + "/approve") +
        "\">\n<input type=\"hidden\" name=\"version\" value=\"" + as_html(version) + "\">\n<button>Approve</button>\n</form>\n";
    return "<h2>Review</h2>\n<form class=\"fields\" method=\"post\" action=\"" + as_html(action + "/comment") +
           "\">\n<label for=\"comment\">Comment</label>\n<textarea id=\"comment\" name=\"text\" rows=\"5\" maxlength=\"10000\" required>\n" + as_html(typed) +
           "</textarea>\n<button>Comment</button>\n</form>\n" + approve;
}

}  // namespace jobs
