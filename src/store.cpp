#include "store.hpp"

#include <sqlite3.h>

#include <nlohmann/json.hpp>

namespace jobs {

static const char* SCHEMA = R"(
PRAGMA journal_mode = WAL;
PRAGMA foreign_keys = ON;
CREATE TABLE IF NOT EXISTS projects (name TEXT PRIMARY KEY, repo TEXT NOT NULL, policy TEXT NOT NULL);
CREATE TABLE IF NOT EXISTS hidden_projects (name TEXT PRIMARY KEY);
CREATE TABLE IF NOT EXISTS changes (
    project TEXT NOT NULL REFERENCES projects(name),
    name TEXT NOT NULL,
    target TEXT NOT NULL,
    submitted TEXT,          -- the commit offered for combining
    submission INTEGER,      -- order of first submission: if two changes conflict, the earlier one stays
    owner TEXT NOT NULL DEFAULT '',  -- who started it; empty in stores from before people had names
    PRIMARY KEY (project, name)
);
CREATE TABLE IF NOT EXISTS tokens (person TEXT PRIMARY KEY, digest TEXT NOT NULL);
CREATE TABLE IF NOT EXISTS outcomes (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    project TEXT NOT NULL,
    change TEXT NOT NULL,
    version TEXT NOT NULL,
    outcome TEXT NOT NULL,   -- included, conflict, failed, held or untested
    reason TEXT NOT NULL,
    run TEXT NOT NULL        -- the run that verified the combination, or empty
);
CREATE INDEX IF NOT EXISTS outcomes_by_change ON outcomes (project, change);
CREATE TABLE IF NOT EXISTS notes (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP,
    project TEXT NOT NULL,
    change TEXT NOT NULL,
    version TEXT NOT NULL,
    person TEXT NOT NULL,
    kind TEXT NOT NULL CHECK (kind IN ('comment', 'approve')),
    text TEXT NOT NULL
);
CREATE TABLE IF NOT EXISTS activity (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    at TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP,
    person TEXT NOT NULL,
    project TEXT NOT NULL,
    action TEXT NOT NULL,
    subject TEXT NOT NULL,   -- the change, run or person it was done to
    detail TEXT NOT NULL     -- such as the version
);
CREATE TABLE IF NOT EXISTS runs (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    project TEXT NOT NULL REFERENCES projects(name),
    target TEXT NOT NULL,
    base TEXT NOT NULL,
    head TEXT NOT NULL,
    policy_digest TEXT NOT NULL,
    runner_digest TEXT NOT NULL,
    required TEXT NOT NULL,
    started TEXT NOT NULL DEFAULT CURRENT_TIMESTAMP,
    state TEXT NOT NULL DEFAULT 'running',
    reason TEXT NOT NULL DEFAULT '',
    tree TEXT,
    conflicts TEXT NOT NULL DEFAULT '[]'
);
CREATE TABLE IF NOT EXISTS inputs (  -- what a check with listed inputs read, so that a later run can reuse its pass
    run_id INTEGER NOT NULL REFERENCES runs(id),
    name TEXT NOT NULL,
    digest TEXT NOT NULL,
    PRIMARY KEY (run_id, name)
);
CREATE TABLE IF NOT EXISTS receipts (
    run_id INTEGER NOT NULL REFERENCES runs(id),
    name TEXT NOT NULL,
    outcome TEXT NOT NULL CHECK (outcome IN ('pass', 'fail', 'inconclusive')),
    reason TEXT NOT NULL,
    seconds REAL NOT NULL,
    log TEXT NOT NULL,
    PRIMARY KEY (run_id, name)
);
CREATE TABLE IF NOT EXISTS access (person TEXT NOT NULL, project TEXT NOT NULL, PRIMARY KEY (person, project));
CREATE TABLE IF NOT EXISTS sign_in_links (digest TEXT PRIMARY KEY, person TEXT NOT NULL, expires TEXT NOT NULL);
CREATE TABLE IF NOT EXISTS emails (email TEXT PRIMARY KEY, person TEXT NOT NULL UNIQUE);  -- who signs in with a company account
)";

static Text as_json(const Texts& texts) {
    return nlohmann::json(texts).dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
}

Store::Store(const fs::path& path) {
    if (sqlite3_open(path.c_str(), &connection_) != SQLITE_OK) throw Error("cannot open " + path.string());
    sqlite3_busy_timeout(connection_, 10000);
    if (sqlite3_exec(connection_, SCHEMA, nullptr, nullptr, nullptr) != SQLITE_OK)
        throw Error("cannot use " + path.string() + ": " + sqlite3_errmsg(connection_));
    if (query("SELECT 1 FROM pragma_table_info('changes') WHERE name = 'owner'").empty())
        query("ALTER TABLE changes ADD COLUMN owner TEXT NOT NULL DEFAULT ''");
}

Store::~Store() { sqlite3_close(connection_); }

std::vector<Row> Store::query(const char* statement, const Texts& values) {
    sqlite3_stmt* prepared = nullptr;
    if (sqlite3_prepare_v2(connection_, statement, -1, &prepared, nullptr) != SQLITE_OK)
        throw Error(Text("database: ") + sqlite3_errmsg(connection_));
    std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)> owner(prepared, sqlite3_finalize);
    for (size_t i = 0; i < values.size(); ++i)
        sqlite3_bind_text(prepared, static_cast<int>(i) + 1, values[i].data(), static_cast<int>(values[i].size()), SQLITE_TRANSIENT);
    std::vector<Row> rows;
    int step;
    while ((step = sqlite3_step(prepared)) == SQLITE_ROW) {
        Row& row = rows.emplace_back();
        for (int column = 0; column < sqlite3_column_count(prepared); ++column) {
            auto value = reinterpret_cast<const char*>(sqlite3_column_text(prepared, column));
            row[sqlite3_column_name(prepared, column)] = value ? value : "";
        }
    }
    if (step != SQLITE_DONE) throw Error(Text("database: ") + sqlite3_errmsg(connection_));
    return rows;
}

std::optional<Row> Store::first(const char* statement, const Texts& values) {
    auto rows = query(statement, values);
    return rows.empty() ? std::nullopt : std::optional(rows.front());
}

// Projects and changes

void Store::save_project(const Text& name, const fs::path& repository, const fs::path& policy) {
    query("INSERT INTO projects VALUES (?, ?, ?) ON CONFLICT (name) DO UPDATE SET repo = excluded.repo, policy = excluded.policy",
          {name, repository.string(), policy.string()});
    query("DELETE FROM hidden_projects WHERE name = ?", {name});
}

void Store::hide_project(const Text& name) { query("INSERT OR IGNORE INTO hidden_projects VALUES (?)", {name}); }

std::optional<Row> Store::project(const Text& name) { 
    return first("SELECT * FROM projects WHERE name = ? AND name NOT IN (SELECT name FROM hidden_projects)", {name});
}

std::vector<Row> Store::projects() { 
    return query("SELECT * FROM projects WHERE name NOT IN (SELECT name FROM hidden_projects) ORDER BY name");
}

void Store::add_change(const Text& project, const Text& name, const Text& target, const Text& owner) {
    query("INSERT INTO changes (project, name, target, owner) VALUES (?, ?, ?, ?)", {project, name, target, owner});
}

void Store::submit_change(const Text& project, const Text& name, const Text& commit) {
    query("UPDATE changes SET submitted = ?, submission = coalesce(submission, "
          "(SELECT coalesce(max(submission), 0) + 1 FROM changes)) WHERE project = ? AND name = ?", {commit, project, name});
}

void Store::remove_change(const Text& project, const Text& name) {
    query("DELETE FROM changes WHERE project = ? AND name = ?", {project, name});
    query("DELETE FROM notes WHERE project = ? AND change = ?", {project, name});
}

std::optional<Row> Store::change(const Text& project, const Text& name) {
    return first("SELECT * FROM changes WHERE project = ? AND name = ?", {project, name});
}

std::vector<Row> Store::changes(const Text& project) {
    return query("SELECT * FROM changes WHERE project = ? ORDER BY name", {project});
}

std::vector<Row> Store::submitted_changes(const Text& project, const Text& target) {
    return query("SELECT * FROM changes WHERE project = ? AND target = ? AND submitted IS NOT NULL ORDER BY submission", {project, target});
}

void Store::save_outcome(const Text& project, const Text& change, const Text& version, const Text& outcome, const Text& reason, const Text& run) {
    query("INSERT INTO outcomes (project, change, version, outcome, reason, run) VALUES (?, ?, ?, ?, ?, ?)", {project, change, version, outcome, reason, run});
}

std::optional<Row> Store::latest_outcome(const Text& project, const Text& change) {
    return first("SELECT * FROM outcomes WHERE project = ? AND change = ? ORDER BY id DESC LIMIT 1", {project, change});
}

Text Store::latest_combined_run(const Text& project, const Text& target) {
    auto latest = first("SELECT outcomes.run FROM outcomes JOIN changes ON changes.project = outcomes.project AND changes.name = outcomes.change "
                        "WHERE outcomes.project = ? AND changes.target = ? ORDER BY outcomes.id DESC LIMIT 1", {project, target});
    return latest ? (*latest)["run"] : "";
}

std::vector<Row> Store::included_in(const Text& run) {
    return query("SELECT DISTINCT change, version FROM outcomes WHERE run = ? AND outcome IN ('included', 'landed') ORDER BY change", {run});
}

void Store::add_note(const Text& project, const Text& change, const Text& version, const Text& person, const Text& kind, const Text& text) {
    query("INSERT INTO notes (project, change, version, person, kind, text) VALUES (?, ?, ?, ?, ?, ?)", {project, change, version, person, kind, text});
}

std::vector<Row> Store::notes(const Text& project, const Text& change) {
    return query("SELECT * FROM notes WHERE project = ? AND change = ? ORDER BY id", {project, change});
}

void Store::record(const Activity& it) {
    query("INSERT INTO activity (person, project, action, subject, detail) VALUES (?, ?, ?, ?, ?)",
          {it.person, it.project, it.action, it.subject, it.detail});
}

std::vector<Row> Store::activity(const Text& project) {
    return query("SELECT * FROM activity WHERE ? IN ('', project) ORDER BY id", {project});
}

// Access and sign-in links

Text Store::start_run(const Inputs& in, const Texts& required) {
    query("INSERT INTO runs (project, target, base, head, policy_digest, runner_digest, required) VALUES (?, ?, ?, ?, ?, ?, ?)",
          {in.project, in.target, in.base, in.head, in.policy_digest, in.runner_digest, as_json(required)});
    return std::to_string(sqlite3_last_insert_rowid(connection_));
}

void Store::record_merge(const Text& run, const Text& tree, const Texts& conflicts) {
    query("UPDATE runs SET tree = nullif(?, ''), conflicts = ? WHERE id = ?", {conflicts.empty() ? tree : "", as_json(conflicts), run});
}

void Store::finish_run(const Text& run, const Text& state, const Text& reason) {
    query("UPDATE runs SET state = ?, reason = ? WHERE id = ?", {state, reason, run});
}

void Store::add_receipt(const Text& run, const Receipt& receipt) {
    query("INSERT INTO receipts VALUES (?, ?, ?, ?, ?, ?)",
          {run, receipt.name, receipt.outcome, receipt.reason, std::to_string(receipt.seconds), receipt.log});
}

std::optional<Row> Store::run(const Text& number) { return first("SELECT * FROM runs WHERE id = ?", {number}); }

std::vector<Row> Store::runs(const Text& project) { return query("SELECT * FROM runs WHERE project = ? ORDER BY id", {project}); }

std::vector<Row> Store::unfinished_runs(const Text& project) {
    return query("SELECT * FROM runs WHERE state = 'running' AND project = ?", {project});
}

std::optional<Row> Store::latest_attempt(const Inputs& in) {
    return first("SELECT * FROM runs WHERE project = ? AND target = ? AND base = ? AND head = ? "
                 "AND policy_digest = ? AND runner_digest = ? ORDER BY id DESC LIMIT 1",
                 {in.project, in.target, in.base, in.head, in.policy_digest, in.runner_digest});
}

void Store::remember_inputs(const Text& run, const Text& check, const Text& digest) {
    query("INSERT OR REPLACE INTO inputs VALUES (?, ?, ?)", {run, check, digest});
}

std::optional<Row> Store::passed_with(const Text& project, const Text& check, const Text& digest) {
    return first("SELECT receipts.* FROM inputs JOIN receipts USING (run_id, name) JOIN runs ON runs.id = run_id "
                 "WHERE runs.project = ? AND name = ? AND digest = ? AND outcome = 'pass' ORDER BY run_id DESC LIMIT 1",
                 {project, check, digest});
}

std::vector<Row> Store::receipts(const Text& run) { return query("SELECT * FROM receipts WHERE run_id = ?", {run}); }

}  // namespace jobs
