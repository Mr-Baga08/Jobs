#include "zoho.hpp"

#include <openssl/evp.h>

#include <algorithm>
#include <chrono>
#include <nlohmann/json.hpp>

#include "commands.hpp"
#include "process.hpp"

namespace jobs {

using Json = nlohmann::json;

// Zoho's sign-in servers, one for each data centre, as https://accounts.zoho.com/oauth/serverinfo lists them.
static const Texts ACCOUNT_SERVERS = {"https://accounts.zoho.com", "https://accounts.zoho.eu", "https://accounts.zoho.in", "https://accounts.zohohq.in",
                                      "https://accounts.zoho.ae", "https://accounts.zoho.com.au", "https://accounts.zoho.sg", "https://accounts.zoho.jp",
                                      "https://accounts.zoho.uk", "https://accounts.zohocloud.ca", "https://accounts.zoho.sa"};

// For tests only: a stand-in for Zoho on this computer, named by whoever starts Jobs.
static Text stand_in() {
    const char* server = getenv("JOBS_ZOHO_STAND_IN");
    return server && Text(server).starts_with("http://127.0.0.1:") ? server : "";
}

static Texts servers() {
    Texts known = ACCOUNT_SERVERS;
    if (!stand_in().empty()) known.push_back(stand_in());
    return known;
}

fs::path zoho_settings() { return home_folder() / ".config/jobs/zoho.env"; }

static std::map<Text, Text> read_values(const fs::path& path) {
    if ((fs::status(path).permissions() & (fs::perms::group_all | fs::perms::others_all)) != fs::perms::none)
        throw Error("other users can read " + path.string() + "; run: chmod 600 " + path.string());
    std::map<Text, Text> values;
    for (const Text& line : split(read_file(path), '\n'))
        if (size_t equals = line.find('='); equals != Text::npos && !line.starts_with('#')) values[trim(line.substr(0, equals))] = trim(line.substr(equals + 1));
    return values;
}

std::optional<Zoho> read_zoho() {
    if (!fs::exists(zoho_settings())) return std::nullopt;
    auto values = read_values(zoho_settings());
    Zoho zoho{values["ZOHO_CLIENT_ID"], values["ZOHO_CLIENT_SECRET"], split(values["ZOHO_DOMAINS"], ' ')};
    std::erase_if(zoho.domains, [](const Text& domain) { return domain.empty(); });
    if (zoho.client_id.empty() || zoho.client_secret.empty() || zoho.domains.empty()) return std::nullopt;
    return zoho;
}

void save_zoho(const Text& client_id, const Text& client_secret, const Text& domains) {
    Text secret = trim(client_secret);
    if (secret.empty() && fs::exists(zoho_settings())) secret = read_values(zoho_settings())["ZOHO_CLIENT_SECRET"];
    Texts listed;
    for (Text domain : split(domains, ' ')) {
        domain = trim(domain);
        std::ranges::transform(domain, domain.begin(), [](unsigned char c) { return std::tolower(c); });
        if (domain.empty()) continue;
        if (!std::ranges::all_of(domain, [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '-'; }) || !domain.contains('.'))
            throw Error("'" + domain + "' is not a domain such as example.com");
        listed.push_back(domain);
    }
    auto plain = [](const Text& text) { return std::ranges::all_of(text, [](char c) { return std::isgraph(static_cast<unsigned char>(c)); }); };
    if (trim(client_id).empty() || secret.empty() || listed.empty() || !plain(trim(client_id)) || !plain(secret))
        throw Error("Zoho needs a client ID, a client secret and at least one company domain");
    const fs::path fresh = zoho_settings().string() + ".new";
    fs::create_directories(fresh.parent_path());
    write_file(fresh, "");
    fs::permissions(fresh, fs::perms::owner_read | fs::perms::owner_write);
    write_file(fresh, "ZOHO_CLIENT_ID=" + trim(client_id) + "\nZOHO_CLIENT_SECRET=" + secret + "\nZOHO_DOMAINS=" + join(listed, " ") + "\n");
    fs::rename(fresh, zoho_settings());
}

static Text base64url(View bytes) {
    Text encoded(4 * ((bytes.size() + 2) / 3) + 1, '\0');
    const int size = EVP_EncodeBlock(reinterpret_cast<unsigned char*>(encoded.data()), reinterpret_cast<const unsigned char*>(bytes.data()), static_cast<int>(bytes.size()));
    encoded.resize(static_cast<size_t>(size));
    while (encoded.ends_with('=')) encoded.pop_back();
    std::ranges::replace(encoded, '+', '-');
    std::ranges::replace(encoded, '/', '_');
    return encoded;
}

static Text from_base64url(Text text) {
    std::ranges::replace(text, '-', '+');
    std::ranges::replace(text, '_', '/');
    const size_t padding = (4 - text.size() % 4) % 4;
    text.append(padding, '=');
    Text plain(text.size(), '\0');
    const int size = EVP_DecodeBlock(reinterpret_cast<unsigned char*>(plain.data()), reinterpret_cast<const unsigned char*>(text.data()), static_cast<int>(text.size()));
    if (size < 0) throw Error("Zoho's answer is not readable");
    plain.resize(static_cast<size_t>(size) - padding);
    return plain;
}

static Text encoded(View text) {
    Text safe;
    for (unsigned char c : text) {
        if (std::isalnum(c) || c == '-' || c == '.' || c == '_' || c == '~') safe += static_cast<char>(c);
        else safe += std::format("%{:02X}", c);
    }
    return safe;
}

static Text callback(const Text& address) { return address + "/auth/zoho/callback"; }

ZohoStart start_zoho(const Zoho& zoho, const Text& address) {
    const Text state = new_secret(), verifier = new_secret() + new_secret();
    const Text challenge = base64url(from_hex(sha256(verifier)));
    return {(stand_in().empty() ? ACCOUNT_SERVERS[0] : stand_in()) + "/oauth/v2/auth?response_type=code&scope=openid%20email%20profile&client_id=" + encoded(zoho.client_id) +
                "&redirect_uri=" + encoded(callback(address)) + "&state=" + state + "&code_challenge=" + challenge + "&code_challenge_method=S256",
            state + "." + verifier};
}

// One line of a curl settings file, so that the secret never shows in the list of running programs.
static Text setting(const Text& name, const Text& value) {
    Text quoted;
    for (char c : value) quoted += c == '\n' ? Text("\\n") : c == '"' || c == '\\' ? Text("\\") + c : Text(1, c);
    return name + " = \"" + quoted + "\"\n";
}

static Json token_answer(const Zoho& zoho, const Text& server, const Text& address, const Text& code, const Text& verifier) {
    Text settings = setting("url", server + "/oauth/v2/token") + setting("write-out", "\n%{http_code}");
    for (const auto& [name, value] : std::map<Text, Text>{{"grant_type", "authorization_code"}, {"client_id", zoho.client_id}, {"client_secret", zoho.client_secret},
                                                          {"redirect_uri", callback(address)}, {"code", code}, {"code_verifier", verifier}})
        settings += setting("data-urlencode", name + "=" + value);
    Result result = run({"curl", "-q", "--silent", "--show-error", "--max-time", "20", "--proto", stand_in().empty() ? "=https" : "=https,http", "--config", "-"}, settings, {"PATH=/usr/bin:/bin"});
    const size_t end = result.out.rfind('\n');
    if (result.exit_code != 0 || end == Text::npos || !result.out.substr(end + 1).starts_with('2')) throw Error("Zoho did not confirm the sign-in; try again");
    try {
        return Json::parse(result.out.substr(0, end));
    } catch (const Json::exception&) {
        throw Error("Zoho's answer is not readable");
    }
}

// The claims of the ID token, after checking who issued it, for whom, and until when.
static Json claims_of(const Json& answer, const Zoho& zoho, const Text& server) {
    const Texts parts = split(answer.value("id_token", ""), '.');
    if (parts.size() != 3) throw Error("Zoho sent no proof of who you are");
    Json claims = Json::parse(from_base64url(parts[1]), nullptr, false);
    if (!claims.is_object()) throw Error("Zoho's answer is not readable");
    Text issuer = claims.value("iss", ""), host = server.substr(server.find("//") + 2);
    if (issuer.contains("//")) issuer = issuer.substr(issuer.find("//") + 2);
    const Json audience = claims.value("aud", Json());
    const bool for_us = audience == zoho.client_id || (audience.is_array() && std::ranges::contains(audience, Json(zoho.client_id)));
    const auto now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    if (issuer != host || !for_us || !claims.value("exp", Json(0)).is_number() || claims["exp"].get<long long>() <= now)
        throw Error("Zoho's proof is not for this page, or it has expired; try again");
    return claims;
}

Text finish_zoho(const Zoho& zoho, const Text& address, const std::map<Text, Text>& query, const Text& cookie) {
    const size_t dot = cookie.find('.');
    auto given = [&](const char* name) { auto found = query.find(name); return found == query.end() ? Text() : found->second; };
    if (dot == Text::npos || given("state").empty() || sha256(given("state")) != sha256(cookie.substr(0, dot)) || given("code").empty())
        throw Error("this sign-in was not started here, or took too long; start again");
    const Text server = given("accounts-server").empty() ? (stand_in().empty() ? ACCOUNT_SERVERS[0] : stand_in()) : given("accounts-server");
    if (!std::ranges::contains(servers(), server)) throw Error("that is not one of Zoho's sign-in servers");
    Json claims;
    try {
        claims = claims_of(token_answer(zoho, server, address, given("code"), cookie.substr(dot + 1)), zoho, server);
    } catch (const Json::exception&) {
        throw Error("Zoho's answer is not readable");
    }
    Text email = claims.value("email", Json("")).is_string() ? claims["email"].get<Text>() : "";
    std::ranges::transform(email, email.begin(), [](unsigned char c) { return std::tolower(c); });
    const Json verified = claims.value("email_verified", Json(false));
    if (email.empty() || !(verified == true || verified == "true")) throw Error("Zoho has not verified your email address");
    const Text domain = email.substr(email.rfind('@') + 1);
    if (!email.contains('@') || !std::ranges::contains(zoho.domains, domain)) throw Error(email + " is not a company address, so it can not sign in here");
    return email;
}

}  // namespace jobs
