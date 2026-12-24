// Commands for the administrator: projects, people, the settings page and connections to other tools.
#pragma once
#include "commands.hpp"

namespace jobs {

Exit register_project(const Session& session, const Arguments& arguments);
Exit unregister_project(const Session& session, const Arguments& arguments);
Exit allow(const Session& session, const Arguments& arguments);
Exit make_token(const Session& session, const Arguments& arguments);
Exit revoke(const Session& session, const Arguments& arguments);
Exit list_people(const Session& session, const Arguments& arguments);
Exit grant(const Session& session, const Arguments& arguments);
Exit withdraw(const Session& session, const Arguments& arguments);
Exit show_page(const Session& session, const Arguments& arguments);  // for people, not the administrator
Exit setup(const Session& session, const Arguments& arguments);
Exit show_in_plane(const Session& session, const Arguments& arguments);
Exit backup(const Session& session, const Arguments& arguments);
Exit restore(const Session& session, const Arguments& arguments);
Exit release_version(const Session& session, const Arguments& arguments);

}  // namespace jobs
