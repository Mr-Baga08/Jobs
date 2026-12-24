// Signing in to the review page with a company Zoho account (OpenID Connect), when the page is offered at a public
// https address. Only a verified address at one of the company's own domains gets in, and a new person has no projects.
//
// The answer of Zoho's token server is trusted because Jobs fetches it itself over TLS from a known Zoho address, as
// OpenID Connect allows for this flow. State and PKCE tie the answer to the browser that asked.
#pragma once
#include <map>
#include <optional>

#include "base.hpp"

namespace jobs {

struct Zoho {
    Text client_id, client_secret;
    Texts domains;  // such as example.com; an address at any other domain is refused
};

fs::path zoho_settings();                     // readable by this account only
std::optional<Zoho> read_zoho();              // if it is set up
// Save the settings. An empty secret keeps the one saved before.
void save_zoho(const Text& client_id, const Text& client_secret, const Text& domains);

// Where to send the browser, and the cookie that remembers what was asked. `address` is the public https address.
struct ZohoStart {
    Text location, cookie;
};
ZohoStart start_zoho(const Zoho& zoho, const Text& address);

// Check Zoho's answer and return the verified address, in lower case. Throws with a reason fit to show.
Text finish_zoho(const Zoho& zoho, const Text& address, const std::map<Text, Text>& query, const Text& cookie);

}  // namespace jobs
