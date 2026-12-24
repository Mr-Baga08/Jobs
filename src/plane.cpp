#include "plane.hpp"

#include <algorithm>
#include <map>
#include <nlohmann/json.hpp>

#include "commands.hpp"
#include "connect.hpp"
#include "process.hpp"
#include "report.hpp"

namespace jobs {

using Json = nlohmann::json;

static Text replace_each(View text, const std::map<char, View>& replacements) {
    Text replaced;
    for (char c : text) {
        auto found = replacements.find(c);
        if (found == replacements.end()) replaced += c;
        else replaced += found->second;
    }
    return replaced;
}

// One line of a curl settings file. Passing these on standard input keeps the key out of the list of running programs.
static Text setting(const Text& name, const Text& value) {
    return name + " = \"" + replace_each(value, {{'\\', "\\\\"}, {'"', "\\\""}, {'\n', "\\n"}, {'\r', "\\r"}}) + "\"\n";
}

static void require_protected(const Text& url) {
    Text host = url.starts_with("http://") ? url.substr(7) : "";
    host = host.substr(0, host.find_first_of(":/"));
    if (!url.starts_with("https://") && host != "localhost" && host != "127.0.0.1")
        throw Error("PLANE_BASE_URL must start with https://, or the key could be read on the way");
}

static std::map<Text, Text> read_settings(const fs::path& path) {
    if (!fs::exists(path)) throw Error(path.string() + " does not exist; set up Plane on the settings page");
    auto others = fs::perms::group_all | fs::perms::others_all;
    if ((fs::status(path).permissions() & others) != fs::perms::none)
        throw Error("other users can read " + path.string() + "; run: chmod 600 " + path.string());
    std::map<Text, Text> values;
    for (const Text& line : split(read_file(path), '\n')) {
        size_t equals = line.find('=');
        if (equals == Text::npos || trim(line).starts_with('#')) continue;
        Text value = trim(line.substr(equals + 1));
        if (value.size() > 1 && (value[0] == '"' || value[0] == '\'') && value.back() == value[0]) value = value.substr(1, value.size() - 2);
        values[trim(line.substr(0, equals))] = value;
    }
    return values;
}

Plane::Plane(const fs::path& path) {
    std::map<Text, Text> values = read_settings(path);
    for (const char* name : {"PLANE_BASE_URL", "PLANE_WORKSPACE_SLUG", "PLANE_API_KEY"})
        if (values[name].empty()) throw Error(path.string() + " has no " + name);
    Text url = values["PLANE_BASE_URL"];
    while (url.ends_with('/')) url.pop_back();
    require_protected(url);
    root_ = url + "/api/v1/workspaces/" + values["PLANE_WORKSPACE_SLUG"] + "/";
    headers_ = setting("header", "X-API-Key: " + values["PLANE_API_KEY"]) + setting("header", "Content-Type: application/json");
    if (values.contains("NGROK_USERNAME")) headers_ += setting("user", values["NGROK_USERNAME"] + ":" + values["NGROK_PASSWORD"]);
}

void Plane::show(const Text& work_item, const Text& key, const Text& comment) {
    size_t dash = work_item.find('-');
    auto all_of = [](View part, auto allowed) { return !part.empty() && std::ranges::all_of(part, [&](unsigned char c) { return allowed(c); }); };
    if (dash == Text::npos || !all_of(View(work_item).substr(0, dash), isalnum) || !all_of(View(work_item).substr(dash + 1), isdigit))
        throw Error("'" + work_item + "' is not a work item such as SHOP-12");
    try {
        Json item = Json::parse(call("GET", "work-items/" + work_item + "/"));
        const Text comments = "projects/" + item.at("project").get<Text>() + "/work-items/" + item.at("id").get<Text>() + "/comments/";
        const Text body = Json{{"comment_html", comment}, {"external_source", "jobs"}, {"external_id", key}}.dump(-1, ' ', true, Json::error_handler_t::replace);
        for (Text cursor;;) {  // Plane hands out long lists in pages
            Json page = Json::parse(call("GET", comments + "?per_page=100" + cursor));
            for (const Json& known : page.at("results"))
                if (known.value("external_source", Json()) == "jobs" && known.value("external_id", Json()) == key) {
                    call("PATCH", comments + known.at("id").get<Text>() + "/", body);
                    return;
                }
            if (!page.value("next_page_results", false)) break;
            cursor = "&cursor=" + replace_each(page.at("next_cursor").get<Text>(), {{':', "%3A"}, {'&', "%26"}, {'#', "%23"}, {' ', "%20"}, {'+', "%2B"}});
        }
        call("POST", comments, body);
    } catch (const Json::exception&) {
        throw Error("cannot understand Plane's answer, so it may or may not show this");
    }
}

Text Plane::test() {
    try {
        const size_t count = Json::parse(call("GET", "projects/")).at("results").size();
        return "Jobs can reach Plane and sees " + std::to_string(count) + " projects there.";
    } catch (const Json::exception&) {
        throw Error("cannot understand Plane's answer; check the address");
    }
}

Text Plane::call(const Text& method, const Text& path, const Text& body) {
    // Redirects are not followed: that could hand the key to another server.
    Text settings = headers_ + setting("url", root_ + path) + setting("request", method) + setting("write-out", "\n%{http_code}");
    if (!body.empty()) settings += setting("data-raw", body);
    Result result = run({"curl", "-q", "--silent", "--show-error", "--globoff", "--max-time", "20", "--proto", "=http,https", "--config", "-"},
                        settings, {"PATH=/usr/bin:/bin"});
    if (result.exit_code != 0)
        throw Error("cannot read an answer from Plane, so it may or may not show this: " + trim(result.err));
    size_t end = result.out.rfind('\n');
    Text status = result.out.substr(end + 1);
    if (!status.starts_with('2')) throw Error("Plane answered " + status + " to " + method + " " + path);
    return result.out.substr(0, end);
}

Text plane_comment(const Run& run, const Text& headline) {
    Texts facts = {"Proposed " + run.head.substr(0, 12) + " into " + run.target + " at " + run.base.substr(0, 12)};
    for (const Text& path : run.conflicts) facts.push_back("Conflict in " + path);
    for (const Receipt& check : run.checks) facts.push_back(check.name + ": " + check.outcome);
    auto escape = [](const Text& text) {
        return replace_each(text, {{'&', "&amp;"}, {'<', "&lt;"}, {'>', "&gt;"}, {'"', "&quot;"}, {'\'', "&#x27;"}});
    };
    Text items;
    for (const Text& fact : facts) items += "<li>" + escape(fact) + "</li>";
    return "<p><strong>Jobs run " + run.id + ": " + escape(headline) + "</strong></p><ul>" + items + "</ul>";
}

}  // namespace jobs

namespace jobs {

fs::path plane_settings() { return home_folder() / ".config/jobs/plane.env"; }

void save_plane_settings(const Text& address, const Text& workspace, const Text& key) {
    const fs::path path = plane_settings();
    Text kept = key;
    if (trim(kept).empty() && fs::exists(path)) kept = read_settings(path)["PLANE_API_KEY"];
    for (const Text& value : {address, workspace, kept})
        if (trim(value).empty() || value.find_first_of("\n\r'\"") != Text::npos) throw Error("Plane needs an address, a workspace and a key");
    fs::create_directories(path.parent_path());
    const fs::path fresh = path.string() + ".new";
    write_file(fresh, "");
    fs::permissions(fresh, fs::perms::owner_read | fs::perms::owner_write);
    write_file(fresh, "PLANE_BASE_URL='" + trim(address) + "'\nPLANE_WORKSPACE_SLUG='" + trim(workspace) + "'\nPLANE_API_KEY='" + trim(kept) + "'\n");
    try {
        Plane{fresh};  // refuses an address that is not https
    } catch (const Error&) {
        fs::remove(fresh);
        throw;
    }
    fs::rename(fresh, path);
}

Text work_item_of(const Text& change) {
    const size_t dash = change.find('-');
    if (dash == Text::npos || dash == 0 || !std::isalpha(static_cast<unsigned char>(change[0]))) return "";
    size_t end = dash + 1;
    while (end < change.size() && std::isdigit(static_cast<unsigned char>(change[end]))) ++end;
    if (end == dash + 1 || (end < change.size() && change[end] != '-' && change[end] != '_')) return "";
    Text item = change.substr(0, end);
    std::ranges::transform(item, item.begin(), [](unsigned char c) { return std::toupper(c); });
    return std::ranges::all_of(View(item).substr(0, dash), [](unsigned char c) { return std::isalnum(c); }) ? item : "";
}

static Text change_comment(const ListedChange& change, const Text& link) {
    auto escape = [](const Text& text) { return replace_each(text, {{'&', "&amp;"}, {'<', "&lt;"}, {'>', "&gt;"}, {'"', "&quot;"}}); };
    Text items = "<li>By " + escape(change.owner) + ", for " + escape(change.target) + "</li>";
    if (!change.reason.empty()) items += "<li>" + escape(change.reason) + "</li>";
    items += "<li>Approved by " + escape(change.approved_by.empty() ? "nobody yet" : join(change.approved_by, ", ")) + "</li>";
    return "<p><strong>Jobs: " + escape(change.name) + " is " + escape(state_of(change)) + "</strong></p><ul>" + items + "</ul>" +
           (link.empty() ? "" : "<p><a href=\"" + escape(link) + "\">Open it in Jobs</a></p>");
}

void tell_plane(Checker& checker, const Text& project) {
    if (!fs::exists(plane_settings())) return;
    for (const ListedChange& change : changes_with_outcomes(checker, project)) {
        const Text item = work_item_of(change.name);
        if (item.empty() || change.submitted.empty()) continue;
        const Text root = page_root(checker), link = root.empty() ? "" : root + "project/" + project + "/change/" + change.name;
        const Text comment = change_comment(change, link);
        const fs::path told = checker.home() / "plane" / project / change.name;
        if (fs::exists(told) && read_file(told) == comment) continue;
        try {
            Plane(plane_settings()).show(item, "change-" + project + "-" + change.name, comment);
            fs::create_directories(told.parent_path());
            write_file(told, comment);
        } catch (const Error& problem) {
            checker.store().record({"automatic", project, "plane", change.name, problem.what()});
        }
    }
}

}  // namespace jobs
