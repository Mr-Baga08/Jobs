#include "pages.hpp"

#include <format>
#include <fstream>
#include <set>

#include "automatic.hpp"
#include "hints.hpp"
#include "people.hpp"
#include "report.hpp"
#include "sandbox.hpp"

namespace jobs {

static constexpr size_t LONGEST_SHOWN = 200'000, MOST_RUNS = 20;

static Text fill(Text page, const std::map<Text, Text>& parts) {
    Text filled;
    for (size_t start; (start = page.find("{{")) != Text::npos;) {
        const size_t end = page.find("}}", start);
        filled += page.substr(0, start) + parts.at(page.substr(start + 2, end - start - 2));
        page.erase(0, end + 2);
    }
    return filled + page;
}

Text brand(const Text& root) {
    return "<a class=\"brand\" href=\"" + as_html(root.empty() ? "./" : root) + "\">" + read_file(supplied_file("page/mark.svg")) + "Jobs</a>";
}

Text fill_page(const fs::path& file, std::map<Text, Text> parts) {
    parts["style"] = read_file(supplied_file("page/style.css"));
    parts.try_emplace("brand", brand(""));
    return fill(read_file(supplied_file(file)), parts);
}

Text notice_html(bool done, const Text& words) {
    return Text("<p class=\"notice ") + (done ? "done\" role=\"status\">" : "failed\" role=\"alert\">Nothing was changed: ") + as_html(words) + "</p>\n";
}

Text typed_or(const Form& typed, const Text& field, const Text& otherwise) {
    auto found = typed.find(field);
    return found == typed.end() ? otherwise : found->second;
}

// Where a page is, and so what its links must look like. Everything in it has been checked.
struct Pages::Address {
    Text root;                  // the way back to the first page: "../" for every slash
    Text project, change, run;  // what the address names
    Text verb;                  // what a button here does: test, comment or approve

    Text project_at() const { return root + "project/" + project; }
    Text change_at(const Text& name) const { return project_at() + "/change/" + name; }
};

static Text path_of(const Text& action) { return action.substr(0, action.find('?')); }

static Text way_back(const Text& path) {
    Text root;
    for (char c : path)
        if (c == '/') root += "../";
    return root;
}

static bool names_a_button(const Texts& parts) {  // such as project/shop/test
    const size_t count = parts.size();
    return parts[0] == "project" && ((count == 3 && parts[2] == "test") || (count == 5 && parts[2] == "change" && (parts[4] == "comment" || parts[4] == "approve" || parts[4] == "drop")));
}

bool Pages::owns(const Text& action) { return action.starts_with("project/") || action.starts_with("run/"); }

Pages::Address Pages::read_address(const Text& action) {
    const Text path = path_of(action);
    Address at{way_back(path)};
    Texts parts = split(path, '/');
    if (names_a_button(parts)) {
        at.verb = parts.back();
        parts.pop_back();
    }
    const bool run = parts.size() == 2 && parts[0] == "run", project = parts.size() == 2 && parts[0] == "project",
               change = parts.size() == 4 && parts[0] == "project" && parts[2] == "change";
    if (!run && !project && !change) throw Error("there is no page at this address");
    if (run) require_run_number(parts[1]), at.run = parts[1];
    else require_simple_name(parts[1]), at.project = parts[1];
    if (change) require_simple_name(parts[3]), at.change = parts[3];
    return at;
}

static Text link(const Text& address, const Text& words) { return "<a href=\"" + as_html(address) + "\">" + as_html(words) + "</a>"; }

static Text trail(const Text& root, const Text& project = "") {
    return brand(root) + (project.empty() ? "" : "<span class=\"sep\">/</span>" + link(root + "project/" + project, project));
}

static Text frame(const Text& heading, const Text& trail, const Text& notice, const Text& content) {
    return fill_page("page/review.html", {{"heading", as_html(heading)}, {"trail", trail}, {"notice", notice}, {"content", content}});
}

// A table that scrolls sideways by itself when the screen is narrow. The cells are page text.
static Text table(const Text& label, const Texts& heads, const std::vector<Texts>& rows) {
    Text html = "<div class=\"scroll\" role=\"region\" tabindex=\"0\" aria-label=\"" + as_html(label) + "\"><table>\n<tr>";
    for (const Text& head : heads) html += "<th scope=\"col\">" + as_html(head) + "</th>";
    html += "</tr>\n";
    for (const Texts& row : rows) {
        html += "<tr>";
        for (const Text& cell : row) html += "<td>" + cell + "</td>";
        html += "</tr>\n";
    }
    return html + "</table></div>\n";
}

// Labels and their values, which are page text. A label without a value is left out.
static Text facts(const std::vector<std::pair<Text, Text>>& pairs) {
    Text html = "<dl class=\"facts\">\n";
    for (const auto& [label, value] : pairs)
        if (!value.empty()) html += "<dt>" + as_html(label) + "</dt><dd>" + value + "</dd>\n";
    return html + "</dl>\n";
}

static Text code(const Text& text) { return "<code>" + as_html(text) + "</code>"; }

// A huge log or patch would make the page unusable, so it is cut, and the line at its end says how to see all of it.
static Text limited(Text text, const Text& command) {
    if (text.size() <= LONGEST_SHOWN) return text;
    text.resize(LONGEST_SHOWN);
    return text + "\n[Cut after 200,000 bytes. To see all of it, run: " + command + "]\n";
}

static Text start_of(const fs::path& file, size_t most) {
    std::ifstream input(file, std::ios::binary);
    Text text(most, '\0');
    text.resize(static_cast<size_t>(input.read(text.data(), static_cast<std::streamsize>(most)).gcount()));
    return text;
}

static Text log_html(const Receipt& check, const Text& run) {
    if (!fs::is_regular_file(check.log)) return "<p>No log was kept.</p>\n";
    const Text text = limited(start_of(check.log, LONGEST_SHOWN + 1), "jobs log " + run + " " + check.name);
    return text.empty() ? "<p>Nothing was printed.</p>\n"
                        : "<pre tabindex=\"0\" aria-label=\"Log of " + as_html(check.name) + "\"><span>" + as_html(text) + "</span></pre>\n";
}

void Pages::require_visible(const Address& at) {
    Store& store = checker_.store();
    if (!person_.administrator) {
        if (at.run.empty()) require_project(store, person_.name, at.project);
        else require_run(store, person_.name, at.run);
    } else if (!at.project.empty() && !store.project(at.project)) {
        throw Error("there is no project " + at.project);
    }
}

Text Pages::start_page(const Text& notice) {
    Text list;
    for (const Text& project : checker_.store().projects_of(person_.name)) list += "<li>" + link("project/" + project, project) + "</li>\n";
    return frame("Your projects", brand("") + "<span class=\"who\">" + as_html(person_.name) + "</span>", notice,
                 (list.empty() ? "<p>You have no projects. Ask the administrator for access.</p>\n" : "<ul>\n" + list + "</ul>\n") +
                     account_box(checker_, person_.name));
}

Text Pages::answer(const Request& request) {
    try {
        if (path_of(request.action).empty()) return start_page("");
        if (request.action.starts_with("account/") && request.pressed && !person_.administrator) {
            try {
                return start_page(notice_html(true, change_account(checker_, person_.name, request.action.substr(8), request.form)));
            } catch (const Error& problem) {
                return start_page(notice_html(false, problem.what()));
            }
        }
        const Address at = read_address(request.action);
        require_visible(at);
        Form typed;
        const Text notice = request.pressed && !at.verb.empty() ? act(at, request.form, typed) : "";
        if (at.verb == "drop" && notice.find("class=\"notice done") != Text::npos) return project_page(at, notice);
        return !at.run.empty() ? run_page(at) : at.change.empty() ? project_page(at, notice) : change_page(at, notice, typed);
    } catch (const Error& problem) {
        return frame("Nothing to show", trail(way_back(path_of(request.action))), "", "<p class=\"failed\" role=\"alert\">" + as_html(problem.what()) + "</p>\n");
    }
}

Text Pages::act(const Address& at, const Form& form, Form& typed) {
    try {
        return notice_html(true, apply(at, form));
    } catch (const Error& problem) {
        typed = form;
        return notice_html(false, problem.what());
    }
}

Text Pages::apply(const Address& at, const Form& form) {
    if (at.verb == "test" && !person_.administrator) throw Error("only the administrator can start a test from this page");
    if (at.verb == "test") return start_tests(at.project);
    Review review(checker_, at.project, person_);
    if (at.verb == "comment") {
        review.comment(at.change, typed_or(form, "text"));
        return "Comment added.";
    }
    if (at.verb == "drop") return "Dropped " + at.change + ". Its last version was " + Changes(checker_, at.project, person_).drop(at.change).substr(0, 12) + ".";
    review.approve(at.change, typed_or(form, "version"));
    return "You approved " + at.change + " at " + typed_or(form, "version").substr(0, 12) + ".";
}

// Starts testing for every branch that has submitted changes, as the command that people use after a submit does.
Text Pages::start_tests(const Text& project) {
    std::set<Text> targets;
    for (const Row& change : checker_.store().changes(project))
        if (!change.at("submitted").empty()) targets.insert(change.at("target"));
    if (targets.empty()) return "There are no submitted changes to test.";
    Texts said;
    for (const Text& target : targets) {
        const Text started = start_testing(checker_, project, target);
        said.push_back(target + ": " + (started.empty() ? "the policy of " + project + " has testing after a submit turned off." : started));
        if (!started.empty()) checker_.store().record({person_.name, project, "test", target, ""});
    }
    return join(said, "\n");
}

Text Pages::changes_table(const Address& at) {
    std::vector<Texts> rows;
    for (const ListedChange& change : changes_with_outcomes(checker_, at.project))
        rows.push_back({link(at.change_at(change.name), change.name), as_html(change.owner), as_html(change.target), as_html(state_of(change)),
                        as_html(change.reason), as_html(join(change.approved_by, ", "))});
    return rows.empty() ? "<p>There are no changes.</p>\n" : table("Changes", {"Change", "Owner", "Target", "State", "Reason", "Approved by"}, rows);
}

Text Pages::runs_table(const Address& at) {
    const std::vector<Row> all = checker_.store().runs(at.project);
    std::vector<Texts> rows;
    for (size_t i = all.size(); i > 0 && rows.size() < MOST_RUNS; --i) {
        const Run run = checker_.describe(all[i - 1].at("id"));
        rows.push_back({link(at.root + "run/" + run.id, run.id), as_html(run.started + " UTC"), as_html(run.target), as_html(headline(run))});
    }
    return rows.empty() ? "<p>There are no runs.</p>\n" : table("Latest runs", {"Run", "Time", "Target", "Result"}, rows);
}

Text Pages::project_page(const Address& at, const Text& notice) {
    const Text button = person_.administrator
                            ? "<form method=\"post\" action=\"" + as_html(at.project_at() + "/test") + "\"><button>Test now</button></form>\n"
                            : "";
    return frame(at.project, trail(at.root), notice,
                 getting_started(checker_, at.project) + "<h2>Changes</h2>\n" + changes_table(at) + "<h2>Runs</h2>\n" + button + runs_table(at));
}

Text Pages::differences(const Text& project, const Text& change) {
    try {
        const Text patch = Review(checker_, project, person_).difference(change);
        return trim(patch).empty() ? "<p>There is no difference from the target.</p>\n"
                                   : patch_html(limited(patch, "jobs diff " + project + " " + change));
    } catch (const Error& problem) {
        return "<p class=\"failed\">" + as_html(problem.what()) + "</p>\n";
    }
}

Text Pages::notes_list(const Text& project, const Text& change) {
    Text html;
    for (const Row& note : checker_.store().notes(project, change)) {
        const Text did = note.at("kind") == "approve" ? "approved" : "commented";
        html += "<div class=\"note\"><p>" + as_html(note.at("at") + " UTC  " + note.at("person") + "  " + did + "  " + note.at("version").substr(0, 12)) + "</p>" +
                (note.at("text").empty() ? "" : "<p class=\"said\">" + as_html(note.at("text")) + "</p>") + "</div>\n";
    }
    return html.empty() ? "<p>There are no notes.</p>\n" : html;
}

Text Pages::change_page(const Address& at, const Text& notice, const Form& typed) {
    std::optional<ListedChange> found;
    for (ListedChange& it : changes_with_outcomes(checker_, at.project))
        if (it.name == at.change) found = it;
    if (!found) throw Error("there is no change " + at.change + " in " + at.project);
    const ListedChange& change = *found;
    const Text people = change.approved_by.empty() ? "nobody" : join(change.approved_by, ", ");
    const bool submitted = !change.submitted.empty();
    return frame(change.name, trail(at.root, at.project), notice,
                 facts({{"Owner", as_html(change.owner)}, {"Target", as_html(change.target)}, {"State", as_html(state_of(change))},
                        {"Reason", as_html(change.reason)}, {"Version", submitted ? code(change.submitted) : ""}, {"Approved by", as_html(people)}}) +
                     next_step(checker_, at.project, change, change.owner == person_.name, at.change_at(change.name)) + "<h2>Notes</h2>\n" + notes_list(at.project, change.name) +
                     (submitted ? "<h2>Difference</h2>\n" + differences(at.project, change.name) +
                                      review_forms(at.change_at(change.name), change.submitted, typed_or(typed, "text"), change.owner == person_.name)
                                : ""));
}

Text Pages::run_page(const Address& at) {
    const Run run = checker_.describe(at.run);
    Text checks;
    for (const Receipt& check : run.checks)
        checks += "<h2>" + as_html(check.name) + "</h2>\n" +
                  facts({{"Outcome", as_html(check.outcome)}, {"Reason", as_html(check.reason)}, {"Seconds", std::format("{}", check.seconds)}}) +
                  log_html(check, run.id);
    Texts conflicts;
    for (const Text& path : run.conflicts) conflicts.push_back(as_html(path));
    return frame("Run " + run.id, trail(at.root, run.project), "",
                 facts({{"Result", as_html(headline(run))}, {"Target", as_html(run.target)}, {"Started", as_html(run.started + " UTC")}, {"Base", code(run.base)},
                        {"Head", code(run.head)}, {"Conflicts", join(conflicts, "<br>")}}) + build_it(checker_, run) + checks);
}

}  // namespace jobs
