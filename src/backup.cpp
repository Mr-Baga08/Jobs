#include "backup.hpp"

#include <sqlite3.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <ctime>
#include <memory>
#include <nlohmann/json.hpp>

#include "commands.hpp"
#include "policy.hpp"
#include "repository.hpp"

namespace jobs {

using json = nlohmann::json;

// One SQLite file, open for one job.
class Database {
public:
    explicit Database(const fs::path& file) {
        if (sqlite3_open(file.c_str(), &connection_) != SQLITE_OK) throw Error("cannot open " + file.string());
        sqlite3_busy_timeout(connection_, 10000);
    }
    ~Database() { sqlite3_close(connection_); }
    Database(const Database&) = delete;

    // Runs one statement; the values fill its question marks in order.
    void run(const Text& statement, const Texts& values = {}) {
        Statement prepared = prepare(statement, values);
        if (sqlite3_step(prepared.get()) != SQLITE_DONE) throw failure();
    }
    Texts first_column(const Text& statement) {
        Statement prepared = prepare(statement, {});
        Texts found;
        while (sqlite3_step(prepared.get()) == SQLITE_ROW) found.emplace_back(reinterpret_cast<const char*>(sqlite3_column_text(prepared.get(), 0)));
        return found;
    }
    long count(const Text& table) {
        Statement prepared = prepare("SELECT count(*) FROM " + table, {});
        sqlite3_step(prepared.get());
        return static_cast<long>(sqlite3_column_int64(prepared.get(), 0));
    }

private:
    using Statement = std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)>;

    Statement prepare(const Text& statement, const Texts& values) {
        sqlite3_stmt* prepared = nullptr;
        if (sqlite3_prepare_v2(connection_, statement.c_str(), -1, &prepared, nullptr) != SQLITE_OK) throw failure();
        Statement owner(prepared, sqlite3_finalize);
        for (size_t i = 0; i < values.size(); ++i)
            sqlite3_bind_text(prepared, static_cast<int>(i) + 1, values[i].data(), static_cast<int>(values[i].size()), SQLITE_TRANSIENT);
        return owner;
    }
    Error failure() const { return Error(Text("database: ") + sqlite3_errmsg(connection_)); }

    sqlite3* connection_ = nullptr;
};

static Text stamp(const char* format) {
    const std::time_t now = std::time(nullptr);
    char text[64];
    std::strftime(text, sizeof text, format, std::gmtime(&now));  // UTC
    return text;
}

// Runs tar with the arguments and waits for it. Its output goes where ours goes, so `-` writes to standard output.
static void tar(const Texts& arguments) {
    if (find_program("tar").empty()) throw Error("backups need the tar program");
    const pid_t child = fork();
    if (child < 0) throw Error("cannot start tar");
    if (child == 0) {
        Texts command = {"tar"};
        command.insert(command.end(), arguments.begin(), arguments.end());
        std::vector<char*> words;
        for (const Text& word : command) words.push_back(const_cast<char*>(word.c_str()));
        words.push_back(nullptr);
        execvp("tar", words.data());
        _exit(127);
    }
    int status = 0;
    while (waitpid(child, &status, 0) < 0 && errno == EINTR) {}
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) throw Error("tar failed; see the message above");
}

// A consistent copy of the database. Copying the live file could catch a change half made.
static void copy_database(const fs::path& from, const fs::path& to) {
    Database database(from);
    database.run("VACUUM INTO ?", {to.string()});
}

// A Git bundle of every ref. False if the repository has no commits yet, which is not an error.
static bool bundle(const fs::path& repository, const fs::path& file) {
    if (run_git(repository, {"for-each-ref", "--count=1", "--format=%(refname)"}).out.empty()) return false;
    run_git(repository, {"bundle", "create", file.string(), "--all"});
    return true;
}

// What a repository is, with its bundle in the stage. Its reflogs are not in a bundle, so the store's are copied separately.
static json repository_item(const Text& kind, const Text& project, const fs::path& repository, const fs::path& stage, const Text& what) {
    const Text file = "projects/" + project + (kind == "repository" ? "/repository.bundle" : "/store.bundle");
    fs::create_directories((stage / file).parent_path());
    const bool has_commits = bundle(repository, stage / file);
    return {{"kind", kind}, {"project", project}, {"place", repository.string()}, {"file", has_commits ? file : ""},
            {"bare", trim(run_git(repository, {"rev-parse", "--is-bare-repository"}).out) == "true"},
            {"head", trim(run_git(repository, {"symbolic-ref", "-q", "HEAD"}, {0, 1}).out)},
            {"description", has_commits ? what : what + " It has no commits yet, so only its place is recorded."}};
}

static void add_project(Checker& checker, const Row& row, const fs::path& stage, json& items) {
    const Text name = row.at("name");
    const fs::path policy = row.at("policy");
    items.push_back(repository_item("repository", name, row.at("repo"), stage, "The repository of project " + name + ", as a Git bundle of all its refs."));
    const fs::path store = checker.repository(name).path();
    json copy = repository_item("store repository", name, store, stage, "Jobs' own copy of project " + name + ", as a Git bundle of all its refs.");
    if (fs::exists(store / "logs")) {  // the history of each change, which a bundle does not hold
        copy["reflogs"] = "projects/" + name + "/store-logs";
        fs::copy(store / "logs", stage / copy["reflogs"].get<Text>(), fs::copy_options::recursive);
    }
    items.push_back(copy);
    const Text file = "projects/" + name + "/policy.toml";
    fs::create_directories((stage / file).parent_path());
    fs::copy_file(policy, stage / file);
    items.push_back({{"kind", "policy"}, {"project", name}, {"place", policy.string()}, {"file", file}, {"description", "The policy of project " + name + "."}});
    if (auto trusted = load_policy(policy).trusted_folder; trusted) {
        const Text folder = "projects/" + name + "/trusted";
        fs::copy(*trusted, stage / folder, fs::copy_options::recursive);
        items.push_back({{"kind", "trusted folder"}, {"project", name}, {"place", trusted->string()}, {"file", folder},
                         {"description", "The trusted folder that the policy of project " + name + " reads."}});
    }
}

// Everything the backup holds, with contents.json describing it.
static void stage_everything(Checker& checker, People& people, const fs::path& stage) {
    const fs::path home = checker.home();
    json items = json::array();
    copy_database(home / "jobs.sqlite", stage / "jobs.sqlite");
    items.push_back({{"kind", "database"}, {"file", "jobs.sqlite"}, {"place", (home / "jobs.sqlite").string()},
                     {"description", "Jobs' database: projects, changes, runs, notes and activity."}});
    if (fs::exists(home / "logs")) {
        fs::copy(home / "logs", stage / "logs", fs::copy_options::recursive);
        items.push_back({{"kind", "logs"}, {"file", "logs"}, {"place", (home / "logs").string()}, {"description", "What each check printed."}});
    }
    for (const Row& row : checker.store().projects()) add_project(checker, row, stage, items);
    const fs::path keys = home_folder() / ".ssh/authorized_keys";
    for (const auto& [person, key] : people.keys())
        items.push_back({{"kind", "ssh key"}, {"person", person}, {"public_key", key}, {"place", keys.string()},
                         {"description", "A key with which " + person + " signs in over SSH."}});
    const json contents = {{"jobs_home", home.string()}, {"made", stamp("%Y-%m-%d %H:%M:%S") + " UTC"}, {"items", items}};
    write_file(stage / "contents.json", contents.dump(2, ' ', false, json::error_handler_t::replace) + "\n");
}

void backup_to_stdout(Checker& checker, People& people) {
    TemporaryFolder temporary;
    stage_everything(checker, people, temporary.path);
    tar({"-cf", "-", "-C", temporary.path.string(), "."});
}

// jobs-YYYY-MM-DD-HHMMSS.tar, as backup_to_folder names them
static bool is_backup_name(const Text& file) {
    const Text shape = "jobs-0000-00-00-000000.tar";
    if (file.size() != shape.size()) return false;
    for (size_t i = 0; i < shape.size(); ++i)
        if (shape[i] == '0' ? !std::isdigit(static_cast<unsigned char>(file[i])) : file[i] != shape[i]) return false;
    return true;
}

// Deletes the oldest backup files of the folder until `keep` remain. Other files are never touched.
static void keep_newest(const fs::path& folder, size_t keep) {
    Texts names;
    for (const auto& entry : fs::directory_iterator(folder)) {
        Text file = entry.path().filename().string();
        if (!entry.is_symlink() && entry.is_regular_file() && is_backup_name(file)) names.push_back(file);
    }
    std::sort(names.begin(), names.end());  // the time is in the name, so this is the order they were made
    while (names.size() > keep) {
        fs::remove(folder / names.front());
        names.erase(names.begin());
    }
}

Text backup_to_folder(Checker& checker, People& people, const fs::path& folder, size_t keep) {
    if (!fs::is_directory(folder)) throw Error(folder.string() + " is not a folder; create it first, or give - to write to standard output");
    const Text name = "jobs-" + stamp("%Y-%m-%d-%H%M%S") + ".tar";
    if (fs::exists(folder / name)) throw Error("a backup named " + name + " was made a moment ago; try again in a second");
    TemporaryFolder temporary;
    stage_everything(checker, people, temporary.path);
    const fs::path partial = folder / ("." + name + ".partial");
    try {
        tar({"-cf", partial.string(), "-C", temporary.path.string(), "."});
        fs::rename(partial, folder / name);
    } catch (...) {
        fs::remove(partial);
        throw;
    }
    keep_newest(folder, keep);
    return name;
}

// Where a part of the backup goes on this computer. Only the places under the JOBS_HOME change, to the new one.
static fs::path place_in(const json& item, const fs::path& home) {
    const Text kind = item.at("kind");
    if (kind == "logs") return home / "logs";
    if (kind == "store repository") return home / "repos" / (item.at("project").get<Text>() + ".git");
    return item.at("place").get<Text>();
}

static void refuse_existing(const json& items, const fs::path& home) {
    Texts taken;
    for (const json& item : items) {
        const Text kind = item.at("kind");
        if (kind == "database" || kind == "ssh key" || !fs::exists(place_in(item, home))) continue;
        taken.push_back(place_in(item, home).string());
    }
    if (!taken.empty()) throw Error("these already exist, so nothing was restored: " + join(taken, ", "));
}

// A JOBS_HOME with any project, change, run or activity in it. Jobs creates an empty database on every command, so an empty one is fine.
static bool holds_data(const fs::path& file) {
    if (!fs::exists(file)) return false;
    Database database(file);
    for (const char* table : {"projects", "hidden_projects", "changes", "tokens", "runs", "activity"})
        if (database.count(table) > 0) return true;
    return false;
}

// Copies the saved rows into this database, and points the check logs at this JOBS_HOME.
static void import_database(const fs::path& home, const fs::path& saved, const fs::path& old_home) {
    Database database(home / "jobs.sqlite");
    database.run("PRAGMA foreign_keys = OFF");  // only for this connection, so that the tables can go back in any order
    database.run("ATTACH DATABASE ? AS saved", {saved.string()});
    for (const Text& table : database.first_column("SELECT name FROM saved.sqlite_master WHERE type = 'table' AND name NOT LIKE 'sqlite_%'")) {
        const Text columns = join(database.first_column("SELECT name FROM pragma_table_info('" + table + "', 'saved')"), ", ");
        database.run("INSERT INTO main." + table + " (" + columns + ") SELECT " + columns + " FROM saved." + table);
    }
    database.run("DETACH DATABASE saved");
    const Text old_logs = (old_home / "logs").string(), new_logs = (home / "logs").string();
    database.run("UPDATE receipts SET log = ? || substr(log, length(?) + 1) WHERE substr(log, 1, length(?)) = ?",
                 {new_logs, old_logs, old_logs, old_logs});
}

// A repository comes back as it was: bare stays bare, and a normal one has its branches and its checked out files.
static void restore_repository(const json& item, const fs::path& from, const fs::path& place) {
    const Text kind = item.at("kind"), file = item.at("file"), head = item.at("head");
    const bool bare = kind == "store repository" || item.at("bare");
    if (kind == "store repository") {
        Repository made(place, fs::path());  // with Jobs' own settings, so that undo keeps working
    } else {
        Texts init = {"init", "--quiet"};
        if (bare) init.push_back("--bare");
        init.push_back(place.string());
        run_git(place.parent_path(), init);
    }
    if (!head.empty()) run_git(place, {"symbolic-ref", "HEAD", head});
    if (file.empty()) return;
    run_git(place, {"fetch", "--quiet", "--update-head-ok", (from / file).string(), "+refs/*:refs/*"});
    if (const Text reflogs = item.value("reflogs", Text()); !reflogs.empty()) {  // replaces the entries that the fetch just wrote
        fs::remove_all(place / "logs");
        fs::copy(from / reflogs, place / "logs", fs::copy_options::recursive);
    }
    if (!bare) run_git(place, {"reset", "--quiet", "--hard"});
}

static void restore_item(People& people, const json& item, const fs::path& from, const fs::path& home) {
    const Text kind = item.at("kind");
    if (kind == "database") return;  // see import_database
    if (kind == "ssh key") return people.allow(item.at("person").get<Text>(), item.at("public_key").get<Text>());
    const fs::path place = place_in(item, home);
    fs::create_directories(place.parent_path());
    if (kind == "repository" || kind == "store repository") return restore_repository(item, from, place);
    const fs::path source = from / item.at("file").get<Text>();
    if (kind == "policy") fs::copy_file(source, place);
    else fs::copy(source, place, fs::copy_options::recursive);  // logs and trusted folders
}

void restore_backup(Checker& checker, People& people, const fs::path& file) {
    const fs::path home = checker.home();
    if (!fs::exists(file)) throw Error("there is no backup at " + file.string());
    if (holds_data(home / "jobs.sqlite")) throw Error("this JOBS_HOME already has projects, changes or runs; restore needs an empty one");
    TemporaryFolder temporary;
    tar({"-xpf", file.string(), "-C", temporary.path.string()});  // -p keeps the modes that the policy's digest reads
    const json contents = json::parse(read_file(temporary.path / "contents.json"));
    const json& items = contents.at("items");
    refuse_existing(items, home);
    import_database(home, temporary.path / "jobs.sqlite", contents.at("jobs_home").get<Text>());
    for (const json& item : items) restore_item(people, item, temporary.path, home);
}

}  // namespace jobs
