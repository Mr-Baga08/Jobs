// A very small web server for one person. It exists only while `jobs setup` runs.
//
// Normally only programs on this computer can connect, and every address starts with a secret that changes each time.
// Without it, other users of this computer and other web pages in the same browser get nothing.
// It can also stay open. Then one other computer gets everything with a password, and people who open their own
// sign-in link get what `answer` gives them, from any computer.
#pragma once
#include <functional>
#include <map>

#include "base.hpp"

namespace jobs {

struct Request {
    Text action;                // the address after the secret, such as "allow"; empty for the page itself
    std::map<Text, Text> form;  // what was filled in, if a button was pressed
    bool pressed = false;
    Text person;  // who signed in with a link; empty for the administrator
};

Text as_html(View text);  // safe to put anywhere in a page
std::map<Text, Text> read_form(View body);

std::pair<Text, Text> read_sign_in(View authorization);  // the name and password a browser or Git sent, or two empty texts

// Either where to send the browser, with a cookie to set there, or the secret of a sign-in link for the person.
struct OutsideSignIn {
    Text location, cookie, secret;
};

struct Door {
    int port;
    Text address = "127.0.0.1";  // which of this computer's addresses to listen on
    Text visitor, password;      // the one other computer that may use the password, if the page stays open
    std::function<Text(const Text& secret)> person_of = {};  // whose sign-in link it is, or ""
    std::function<Text()> public_address = {};  // such as https://jobs.example.com, if a web server forwards the page; else ""
    // Signing in with a company account at the public https address, under /auth/zoho. Throws Error to refuse.
    std::function<bool()> outside_ready = {};
    std::function<OutsideSignIn(const Text& action, const Text& cookie)> sign_in_outside = {};
};

// Answer requests. `answer` returns the page to show. Without a visitor, stop when nobody has used the page for half an hour.
void serve_page(const Door& door, const std::function<Text(const Request&)>& answer, const std::function<void(const Text& address)>& ready);

}  // namespace jobs
