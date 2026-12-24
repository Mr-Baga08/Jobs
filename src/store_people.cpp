// The part of the store about people: their tokens, sign-in links and which projects they may use.
#include "store.hpp"

namespace jobs {

void Store::save_token(const Text& person, const Text& digest) {
    query("INSERT INTO tokens VALUES (?, ?) ON CONFLICT (person) DO UPDATE SET digest = excluded.digest", {person, digest});
}

bool Store::remove_token(const Text& person) { return !query("DELETE FROM tokens WHERE person = ? RETURNING person", {person}).empty(); }

Text Store::token(const Text& person) {
    auto found = first("SELECT digest FROM tokens WHERE person = ?", {person});
    return found ? (*found)["digest"] : "";
}

Texts Store::people_with_tokens() {
    Texts people;
    for (Row& row : query("SELECT person FROM tokens")) people.push_back(row["person"]);
    return people;
}

void Store::grant(const Text& person, const Text& project) { query("INSERT OR IGNORE INTO access VALUES (?, ?)", {person, project}); }

bool Store::withdraw(const Text& person, const Text& project) {
    return !query("DELETE FROM access WHERE person = ? AND project = ? RETURNING person", {person, project}).empty();
}

bool Store::has_access(const Text& person, const Text& project) {
    return first("SELECT 1 FROM access WHERE person = ? AND project = ?", {person, project}).has_value();
}

Texts Store::projects_of(const Text& person) {
    Texts projects;
    for (Row& row : query("SELECT project FROM access WHERE person = ? AND project NOT IN (SELECT name FROM hidden_projects) ORDER BY project", {person}))
        projects.push_back(row["project"]);
    return projects;
}

std::vector<Row> Store::activity_seen_by(const Text& person, const Text& project) {
    return query("SELECT * FROM activity WHERE ? IN ('', project) AND project IN (SELECT project FROM access WHERE person = ?) "
                 "AND project NOT IN (SELECT name FROM hidden_projects) ORDER BY id", {project, person});
}

Texts Store::people_with_emails() {
    Texts people;
    for (Row& row : query("SELECT person FROM emails")) people.push_back(row["person"]);
    return people;
}

Texts Store::names_ever_used() {
    Texts names;
    for (Row& row : query("SELECT owner AS name FROM changes UNION SELECT person FROM activity "
                          "UNION SELECT subject FROM activity WHERE action IN ('allow', 'token', 'grant', 'withdraw', 'revoke')"))
        names.push_back(row["name"]);
    return names;
}

Text Store::person_with_email(const Text& email) {
    auto found = first("SELECT person FROM emails WHERE email = ?", {email});
    return found ? (*found)["person"] : "";
}

void Store::add_email(const Text& email, const Text& person) { query("INSERT INTO emails VALUES (?, ?)", {email, person}); }

void Store::forget_person(const Text& person) {
    query("DELETE FROM emails WHERE person = ?", {person});
    query("DELETE FROM access WHERE person = ?", {person});
    query("DELETE FROM sign_in_links WHERE person = ?", {person});
}

void Store::save_link(const Text& digest, const Text& person) {
    query("DELETE FROM sign_in_links WHERE expires <= datetime('now')");
    query("INSERT INTO sign_in_links VALUES (?, ?, datetime('now', '+12 hours'))", {digest, person});
}

Text Store::link_person(const Text& digest) {
    auto found = first("SELECT person FROM sign_in_links WHERE digest = ? AND expires > datetime('now')", {digest});
    return found ? (*found)["person"] : "";
}

// Runs

}  // namespace jobs
