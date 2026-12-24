// Who may sign in: over SSH with a key, over HTTPS with a token, or to the review page with a link. And which projects they may use.
//
// Each SSH key can start only `jobs serve NAME`. The list of keys is the SSH server's own file, ~/.ssh/authorized_keys.
// Lines in it that Jobs did not write are left alone.
#pragma once
#include "arguments.hpp"
#include "store.hpp"

namespace jobs {

// The one rule about who may use what; the administrator is never asked. A refusal reads exactly like the message
// for something that does not exist, so nobody learns which other projects there are.
void require_project(Store& store, const Text& person, const Text& project);
void require_run(Store& store, const Text& person, const Text& number);
void require_access(Store& store, const Text& person, const Arguments& arguments);  // to the PROJECT or RUN that a command names

class People {
public:
    // `home` is where this Jobs keeps its data, and `program` is the full path of bin/jobs.
    People(Store& store, fs::path authorized_keys, const fs::path& home, const fs::path& program);

    void allow(const Text& name, const Text& public_key);  // the text of a .pub file; a person may have several
    Text new_token(const Text& name);                      // shown once; replaces an earlier one
    bool has_token(const Text& name, const Text& token);
    void revoke(const Text& name);                         // removes all keys, the token, links and access
    Texts names();
    std::vector<std::pair<Text, Text>> keys();            // each line Jobs wrote: the person, and the public key as allow takes it
    void grant(const Text& name, const Text& project);
    void withdraw(const Text& name, const Text& project);
    Text new_link(const Text& name);                       // the secret of a new sign-in link
    Text person_of_link(const Text& secret);               // or empty
    // Whose company address this is, verified by its sign-in service. The first time, a person with no projects is made.
    Text person_with_email(const Text& email);

private:
    Text name_in(View line) const;  // whose line it is, or "" if Jobs did not write it
    void replace(const Texts& lines) const;

    Store& store_;
    fs::path file_;
    Text start_, program_;
};

}  // namespace jobs
