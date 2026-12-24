#include "setup.hpp"

#include <algorithm>

#include "connect.hpp"
#include "github.hpp"
#include "hints.hpp"
#include "machine.hpp"
#include "plane.hpp"
#include "zoho.hpp"

namespace jobs {

Text Setup::answer(const Request& request) {
    Form form = request.form;
    if (!request.person.empty()) return Pages(checker_, {request.person, false}).answer(request);  // never the settings
    if (Pages::owns(request.action)) return Pages(checker_, {administrator_}).answer(request);
    if (!request.pressed) return page("", {});
    try {
        return page(notice_html(true, apply(request.action, form)), {});
    } catch (const Error& problem) {
        return page(notice_html(false, problem.what()), form);
    }
}

// The buttons for GitHub and Plane. Returns what was done, or "" for another button.
Text Setup::connect(const Text& action, Form& form) {
    const Text name = trim(form["name"]);
    if (action == "github") {
        connect_repository(checker_, checker_.project(name)["name"], form["address"]);
        checker_.store().record({administrator_, name, "connect", "github", connected_address(checker_, name)});
        return "Saved. On GitHub, open the repository's Settings, Deploy keys, Add deploy key, paste this key and tick Allow write access. "
               "Then press Test.\n" + git_key(checker_, name);
    }
    if (action == "github-test") return test_repository(checker_, checker_.project(name)["name"]);
    if (action == "release") {
        release(checker_, {administrator_}, checker_.project(name)["name"], trim(form["version"]), "main", "origin");
        return "Sent main of " + name + " to " + connected_address(checker_, name) + " as " + trim(form["version"]) + ".";
    }
    if (action == "plane") {
        save_plane_settings(form["address"], form["workspace"], form["key"]);
        checker_.store().record({administrator_, "", "connect", "plane", trim(form["address"])});
        form.erase("key");
        return "Saved. " + Plane(plane_settings()).test();
    }
    if (action == "plane-test") return Plane(plane_settings()).test();
    if (action == "zoho") {
        save_zoho(form["client"], form["secret"], form["domains"]);
        form.erase("secret");
        checker_.store().record({administrator_, "", "connect", "zoho", trim(form["domains"])});
        return "Saved. People with a verified address at " + trim(form["domains"]) + " can now sign in with Zoho, and see no projects until you tick them.";
    }
    return "";
}

Text Setup::apply(const Text& action, Form& form) {
    if (Text done = connect(action, form); !done.empty()) return done;
    const Text name = trim(form["name"]);
    if (action == "token" || (action == "allow" && trim(form["key"]).empty())) {
        const Text token = people_.new_token(name);
        checker_.store().record({administrator_, "", "token", name, ""});
        return "Token for " + name + ", shown only now: " + token;
    }
    if (action == "allow") {
        people_.allow(name, form["key"]);
        checker_.store().record({administrator_, "", "allow", name, ""});
        return name + " can now sign in with that key.";
    }
    if (action == "revoke") {
        people_.revoke(name);
        checker_.store().record({administrator_, "", "revoke", name, ""});
        return name + " can no longer sign in. Their changes are kept.";
    }
    if (action == "access") {
        save_access(name, form);
        return "Saved the projects of " + name + ".";
    }
    if (action == "remove") {
        checker_.store().hide_project(checker_.project(name)["name"]);
        checker_.store().record({administrator_, name, "unregister", name, ""});
        return "Removed " + name + ". Its repository and history are kept. Add it again to bring it back.";
    }
    if (action == "project") {
        save_project(name, trim(form["repository"]), form["policy"]);
        checker_.store().record({administrator_, name, "register", name, ""});
        return "Saved " + name + ".";
    }
    throw Error("there is no such button");
}

void Setup::save_access(const Text& name, const Form& form) {
    const Texts had = checker_.store().projects_of(name);
    for (Row& row : checker_.store().projects()) {
        const Text project = row["name"];
        const bool ticked = form.contains("project-" + project);
        if (ticked == (std::ranges::find(had, project) != had.end())) continue;
        if (ticked) people_.grant(name, project);
        else people_.withdraw(name, project);
        checker_.store().record({administrator_, project, ticked ? "grant" : "withdraw", name, ""});
    }
}

// A policy from this page is kept next to Jobs' data. One that already lives elsewhere is changed where it is.
void Setup::save_project(const Text& name, const fs::path& repository, const Text& policy) {
    require_simple_name(name);
    auto known = checker_.store().project(name);
    if (!repository.is_absolute() && !known) return save_project(name, import_repository(checker_, name, repository), policy);
    if (!repository.is_absolute()) throw Error("give the full path of the repository, starting with /");
    const fs::path file = known ? fs::path((*known)["policy"]) : checker_.home() / "policies" / (name + ".toml");
    const fs::path fresh = file.string() + ".new";
    fs::create_directories(file.parent_path());
    write_file(fresh, policy);
    try {
        Checker::require_usable(repository, fresh);
    } catch (const Error&) {
        fs::remove(fresh);
        throw;
    }
    fs::rename(fresh, file);
    checker_.register_project(name, repository, file);
}

// The sizes on one line, then only what needs attention.
static Text machine_summary(const fs::path& home) {
    Texts sizes;
    Text attention;
    for (const Finding& it : inspect_machine(home)) {
        if (it.is_size) sizes.push_back(it.found);
        if (!it.advice.empty())
            attention += Text("<p") + (it.state == Finding::PROBLEM ? " class=\"problem\"" : "") + ">" + as_html(it.subject + ": " + it.found + ". " + it.advice) + "</p>\n";
    }
    return "<p>" + as_html(join(sizes, ", ")) + "</p>\n" + attention;
}

static Text hidden_name(const Text& name) { return "<input type=\"hidden\" name=\"name\" value=\"" + as_html(name) + "\">"; }

// A box for every project, ticked if the person may use it.
static Text access_form(Store& store, const Text& name) {
    const Texts had = store.projects_of(name);
    Text boxes;
    for (Row& row : store.projects()) {
        const Text project = row["name"], ticked = std::ranges::find(had, project) != had.end() ? " checked" : "";
        boxes += "<label><input type=\"checkbox\" name=\"project-" + as_html(project) + "\"" + ticked + "> " + as_html(project) + "</label> ";
    }
    if (boxes.empty()) return "";
    return "<form method=\"post\" action=\"access\">" + hidden_name(name) + boxes + "<button aria-label=\"Save projects of " + as_html(name) +
           "\">Save</button></form>";
}

Text Setup::people_list() {
    Text list;
    for (const Text& name : people_.names())
        list += "<li>" + as_html(name) + access_form(checker_.store(), name) + "<form method=\"post\" action=\"revoke\">" + hidden_name(name) +
                "<button formaction=\"token\" aria-label=\"New token for " + as_html(name) + "\">New token</button> <button aria-label=\"Remove " +
                as_html(name) + "\">Remove</button></form></li>\n";
    return list;
}

static Text project_form(const Text& name, const Text& repository, const Text& policy, bool known) {
    const Text id = as_html(known ? "project-" + name : "new-project");
    return "<form class=\"fields\" method=\"post\" action=\"project\">\n" +
           (known ? "<input type=\"hidden\" name=\"name\" value=\"" + as_html(name) + "\">"
                  : "<label for=\"" + id + "-name\">Name</label><input id=\"" + id + "-name\" name=\"name\" required value=\"" + as_html(name) + "\">") +
           "\n<label for=\"" + id + "-repository\">Git folder</label><input id=\"" + id + "-repository\" name=\"repository\" required value=\"" + as_html(repository) + "\">\n" +
           (known ? "" : "<small>Where the code is on this server, such as /home/jobs/repositories/shop, or a GitHub repository to copy, "
                         "such as example/shop</small>\n") + "<label for=\"" + id +
           "-policy\">Tests</label><textarea id=\"" + id + "-policy\" name=\"policy\" rows=\"12\" spellcheck=\"false\" required>\n" + as_html(policy) +
           "</textarea>\n<button>" + (known ? "Save" : "Add") + "</button></form>\n" +
           (known ? "<form method=\"post\" action=\"remove\"><input type=\"hidden\" name=\"name\" value=\"" + as_html(name) + "\"><button aria-label=\"Remove " +
                        as_html(name) + "\">Remove</button></form>\n" : "");
}

// Where releases go, the key that GitHub must know, and the button that sends one.
Text Setup::github_form(const Text& name) {
    const Text address = connected_address(checker_, name), hidden = hidden_name(name);
    const fs::path key = checker_.home() / "keys" / (name + ".pub");
    Text html = "<h3>GitHub</h3>\n<form class=\"fields\" method=\"post\" action=\"github\">" + hidden + "<label for=\"github-" + as_html(name) +
                "\">Repository</label><input id=\"github-" + as_html(name) + "\" name=\"address\" placeholder=\"example/" + as_html(name) + "\" value=\"" +
                as_html(address) + "\">\n<button>Save</button>" + (address.empty() ? "" : " <button formaction=\"github-test\">Test</button>") + "</form>\n";
    if (fs::exists(key)) html += "<p>Deploy key, with write access: <code>" + as_html(trim(read_file(key))) + "</code></p>\n";
    if (!address.empty())
        html += "<form class=\"fields\" method=\"post\" action=\"release\">" + hidden + "<label for=\"version-" + as_html(name) +
                "\">Version</label><input id=\"version-" + as_html(name) + "\" name=\"version\" required placeholder=\"v1.0\">\n" +
                "<button>Send main to GitHub</button><small>Only a tested main branch is sent, with this version as its tag.</small></form>\n";
    return html;
}

// The address, the workspace and whether a key is saved; the key itself is never shown again.
static Text plane_form() {
    std::map<Text, Text> saved;
    if (fs::exists(plane_settings()))
        for (const Text& line : split(read_file(plane_settings()), '\n'))
            if (size_t equals = line.find("='"); equals != Text::npos) saved[line.substr(0, equals)] = line.substr(equals + 2, line.size() - equals - 3);
    const bool has_key = !saved["PLANE_API_KEY"].empty();
    return "<form class=\"fields\" method=\"post\" action=\"plane\">\n<label for=\"plane-address\">Address</label><input id=\"plane-address\" name=\"address\" "
           "placeholder=\"https://plane.example.com\" value=\"" + as_html(saved["PLANE_BASE_URL"]) + "\">\n<label for=\"plane-workspace\">Workspace</label>"
           "<input id=\"plane-workspace\" name=\"workspace\" value=\"" + as_html(saved["PLANE_WORKSPACE_SLUG"]) + "\">\n<label for=\"plane-key\">API key</label>"
           "<input id=\"plane-key\" name=\"key\" type=\"password\" autocomplete=\"off\" placeholder=\"" + (has_key ? "saved; type a new one to change it" : "") +
           "\">\n<button>Save</button>" + (has_key ? " <button formaction=\"plane-test\">Test</button>" : "") + "</form>\n";
}

// The addresses to register at Zoho, then the client and the company's domains. The secret is never shown again.
Text Setup::zoho_form() {
    const fs::path file = checker_.home() / "page-public-address";
    Text address = fs::exists(file) ? trim(read_file(file)) : "https://jobs.example.com";
    while (address.ends_with('/')) address.pop_back();
    const auto saved = read_zoho();
    return "<p>Register Jobs at Zoho's API console as a server-based application, with the homepage <code>" + as_html(address) +
           "</code> and the redirect address <code>" + as_html(address + "/auth/zoho/callback") + "</code>.</p>\n" +
           "<form class=\"fields\" method=\"post\" action=\"zoho\">\n<label for=\"zoho-client\">Client ID</label><input id=\"zoho-client\" name=\"client\" value=\"" +
           as_html(saved ? saved->client_id : "") + "\">\n<label for=\"zoho-secret\">Client secret</label><input id=\"zoho-secret\" name=\"secret\" type=\"password\" "
           "autocomplete=\"off\" placeholder=\"" + (saved ? "saved; type a new one to change it" : "") + "\">\n<label for=\"zoho-domains\">Company domains</label>"
           "<input id=\"zoho-domains\" name=\"domains\" placeholder=\"example.com example.org\" value=\"" + as_html(saved ? join(saved->domains, " ") : "") +
           "\">\n<button>Save</button></form>\n";
}

Text Setup::project_forms(const Form& typed) {
    const Text chosen = typed_or(typed, "name", "");
    const bool editing = typed.contains("repository");
    bool shown = false;
    Text forms;
    for (Row& project : checker_.store().projects()) {
        const Text name = project["name"];
        const bool failed = editing && chosen == name;
        shown |= failed;
        const Text policy = fs::exists(project["policy"]) ? read_file(project["policy"]) : "";
        forms += "<details" + Text(failed ? " open" : "") + "><summary><a href=\"project/" + as_html(name) + "\">" + as_html(name) + "</a><code>git clone ssh://" +
                 as_html(ssh_address(checker_) + "/" + name) + "</code></summary>\n" +
                 project_form(name, failed ? typed.at("repository") : project["repo"], failed ? typed_or(typed, "policy", "") : policy, true) +
                 github_form(name) + "</details>\n";
    }
    const bool adding = editing && !shown;
    return forms + "<details" + Text(adding ? " open" : "") + "><summary>Add a project</summary>\n" +
           project_form(adding ? chosen : "", adding ? typed.at("repository") : "",
                        adding ? typed_or(typed, "policy", "") : read_file(supplied_file("policies/example.toml")), false) + "</details>\n";
}

Text Setup::page(const Text& notice, const Form& typed) {
    const bool adding_person = typed.contains("key");
    return fill_page("page/setup.html",
                {{"notice", notice}, {"host", as_html(host_name())}, {"machine", machine_summary(checker_.home())}, {"people", people_list()},
                 {"typed_name", adding_person ? as_html(typed_or(typed, "name", "")) : ""}, {"typed_key", as_html(typed_or(typed, "key", ""))},
                 {"projects", project_forms(typed)}, {"plane", plane_form()}, {"zoho", zoho_form()}});
}

}  // namespace jobs
