// What people say about a submitted change before it is taken over: its differences, comments and approvals.
//
// An approval is for one version. After the next submit it no longer counts. Nobody can approve their own change.
#pragma once
#include "changes.hpp"

namespace jobs {

class Review {
public:
    Review(Checker& checker, const Text& project, const Person& person);

    Text version(const Text& name);     // the full ID of the submitted version
    Text difference(const Text& name);  // from the target branch to the submitted version, as a patch
    void comment(const Text& name, const Text& text);
    void approve(const Text& name, const Text& version);  // the full ID of the version that was read; it must still be the submitted one
    std::vector<Row> notes(const Text& name) { return store_.notes(project_, name); }
    Texts approved_by(const Text& name, const Text& version);

private:
    Row submitted(const Text& name);

    Checker& checker_;
    Text project_;
    Person person_;
    Store& store_;
};

// Refuse a run that holds a change without the approvals that the policy asks for.
void require_approvals(Checker& checker, const Run& run);
// Whether this version of a change has the approvals that the policy asks for.
bool has_approvals(Checker& checker, const Text& project, const Text& change, const Text& version);

}  // namespace jobs
