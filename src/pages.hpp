// The pages that show what is being reviewed: a project's changes and runs, one change with its differences, one run with its logs.
// Their looks are in page/review.html. The style that they share with the setup page is in page/style.css.
#pragma once
#include "review.hpp"
#include "web.hpp"

namespace jobs {

using Form = std::map<Text, Text>;

// A page of the page folder with its {{parts}} filled in, and the shared style.
Text fill_page(const fs::path& file, std::map<Text, Text> parts);
Text brand(const Text& root);  // the logo and name, linking to the first page
Text notice_html(bool done, const Text& words);  // what happened, or why nothing was changed
Text typed_or(const Form& typed, const Text& field, const Text& otherwise = "");

class Pages {
public:
    // The pages as this person sees them. Others than the administrator see only their projects, and can only comment and approve.
    Pages(Checker& checker, const Person& person) : checker_(checker), person_(person) {}

    static bool owns(const Text& action);  // whether the address is one of these pages
    // Do what a button asked, then show the page as it is now. Only a button changes anything.
    Text answer(const Request& request);

private:
    struct Address;
    static Address read_address(const Text& action);
    void require_visible(const Address& at);
    Text start_page(const Text& notice);  // the first page of somebody who is not the administrator

    Text act(const Address& at, const Form& form, Form& typed);  // the notice about what a button did
    Text apply(const Address& at, const Form& form);             // returns what was done
    Text start_tests(const Text& project);
    Text project_page(const Address& at, const Text& notice);
    Text changes_table(const Address& at);
    Text runs_table(const Address& at);
    Text change_page(const Address& at, const Text& notice, const Form& typed);
    Text differences(const Text& project, const Text& change);
    Text notes_list(const Text& project, const Text& change);
    Text run_page(const Address& at);

    Checker& checker_;
    Person person_;
};

}  // namespace jobs
