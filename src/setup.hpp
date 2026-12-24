// The page that `jobs setup` shows. Its looks and fixed texts are in page/setup.html. The pages for review are in pages.hpp.
#pragma once
#include "checker.hpp"
#include "pages.hpp"
#include "people.hpp"
#include "web.hpp"

namespace jobs {

class Setup {
public:
    Setup(Checker& checker, People& people, const Text& administrator) : checker_(checker), people_(people), administrator_(administrator) {}

    // Do what was asked, then show the page as it is now. If that failed, say why and keep what was typed.
    Text answer(const Request& request);

private:
    Text apply(const Text& action, Form& form);  // returns what was done
    Text connect(const Text& action, Form& form);
    Text github_form(const Text& name);
    Text zoho_form();
    void save_project(const Text& name, const fs::path& repository, const Text& policy);
    void save_access(const Text& name, const Form& form);  // grant the ticked projects and withdraw the others
    Text people_list();
    Text project_forms(const Form& typed);
    Text page(const Text& notice, const Form& typed);

    Checker& checker_;
    People& people_;
    Text administrator_;
};

}  // namespace jobs
