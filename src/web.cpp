#include "web.hpp"

#include <arpa/inet.h>
#include <openssl/evp.h>
#include <poll.h>
#include <pwd.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <optional>
#include <utility>

#include "pages.hpp"
#include "process.hpp"

namespace jobs {

static constexpr int UNUSED_SECONDS = 30 * 60;
static constexpr size_t LARGEST_REQUEST = 300'000, MOST_CONNECTIONS = 50;
static constexpr std::chrono::seconds LONGEST_REQUEST(10);

Text as_html(View text) {
    Text safe;
    for (char c : text) {
        if (c == '&') safe += "&amp;";
        else if (c == '<') safe += "&lt;";
        else if (c == '>') safe += "&gt;";
        else if (c == '"') safe += "&quot;";
        else if (c == '\'') safe += "&#39;";
        else safe += c;
    }
    return safe;
}

static Text decoded(View text) {
    Text plain;
    for (size_t i = 0; i < text.size(); ++i) {
        auto is_hex = [&](size_t at) { return at < text.size() && std::isxdigit(static_cast<unsigned char>(text[at])); };
        if (text[i] == '%' && is_hex(i + 1) && is_hex(i + 2)) plain += from_hex(text.substr(i + 1, 2)), i += 2;
        else plain += text[i] == '+' ? ' ' : text[i];
    }
    std::erase(plain, '\r');  // browsers end lines with it
    return plain;
}

std::map<Text, Text> read_form(View body) {
    std::map<Text, Text> form;
    for (const Text& field : split(body, '&'))
        if (size_t equals = field.find('='); equals != Text::npos) form[decoded(View(field).substr(0, equals))] = decoded(View(field).substr(equals + 1));
    return form;
}

std::pair<Text, Text> read_sign_in(View authorization) {
    const View scheme = "Basic ";
    const Text encoded = authorization.starts_with(scheme) ? trim(authorization.substr(scheme.size())) : "";
    if (encoded.empty() || encoded.size() > 400) return {};
    Text plain(encoded.size(), '\0');
    const int size = EVP_DecodeBlock(reinterpret_cast<unsigned char*>(plain.data()), reinterpret_cast<const unsigned char*>(encoded.data()),
                                     static_cast<int>(encoded.size()));
    const size_t padding = static_cast<size_t>(std::ranges::count(encoded, '='));
    if (size < 0 || padding > 2) return {};
    plain.resize(static_cast<size_t>(size) - padding);
    const size_t colon = plain.find(':');
    if (colon == Text::npos) return {};
    return {plain.substr(0, colon), plain.substr(colon + 1)};
}

namespace {
struct Connection {
    int file;
    bool from_visitor = false;  // from the computer that may use the password
    bool from_here = false;     // from 127.0.0.1, where a web server on this computer connects from
    explicit Connection(int file) : file(file) {
        const timeval patience{2, 0};  // a slow or silent program cannot hold up the page
        setsockopt(file, SOL_SOCKET, SO_RCVTIMEO, &patience, sizeof patience);
        setsockopt(file, SOL_SOCKET, SO_SNDTIMEO, &patience, sizeof patience);
    }
    Connection(Connection&& other) noexcept : file(std::exchange(other.file, -1)), from_visitor(other.from_visitor), from_here(other.from_here) {}
    Connection& operator=(Connection&& other) noexcept {
        std::swap(file, other.file);
        from_visitor = other.from_visitor;
        from_here = other.from_here;
        return *this;
    }
    ~Connection() {
        if (file >= 0) close(file);
    }
};
}  // namespace

static in_addr parsed(const Text& address) {
    in_addr number;
    if (inet_pton(AF_INET, address.c_str(), &number) != 1) throw Error("'" + address + "' is not an address such as 192.168.1.20");
    return number;
}

static int listen_on(const Door& door) {
    int file = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0), yes = 1;
    setsockopt(file, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
    sockaddr_in here{.sin_family = AF_INET, .sin_port = htons(static_cast<uint16_t>(door.port)), .sin_addr = parsed(door.address)};
    if (bind(file, reinterpret_cast<sockaddr*>(&here), sizeof here) || listen(file, 16))
        throw Error("cannot use port " + std::to_string(door.port) + ": " + std::strerror(errno) + "; choose another with --port");
    return file;
}

static Text header(const Texts& lines, View name) {
    for (const Text& line : lines)
        if (line.size() > name.size() && line[name.size()] == ':' && strncasecmp(line.data(), name.data(), name.size()) == 0)
            return trim(View(line).substr(name.size() + 1));
    return "";
}

// The head of a request as lines, and its body. Empty if it never arrives completely or is too large.
static std::pair<Texts, Text> read_request(int file) {
    Text content;
    char chunk[8192];
    const auto latest = std::chrono::steady_clock::now() + LONGEST_REQUEST;  // a trickle of bytes can not hold up the page
    while (content.size() < LARGEST_REQUEST && std::chrono::steady_clock::now() < latest) {
        ssize_t size = recv(file, chunk, sizeof chunk, 0);
        if (size <= 0) break;
        content.append(chunk, static_cast<size_t>(size));
        size_t end = content.find("\r\n\r\n");
        if (end == Text::npos) continue;
        Texts head = split(View(content).substr(0, end), '\n');
        Text length = header(head, "Content-Length");
        if (length.size() > 6 || !std::ranges::all_of(length, [](unsigned char c) { return std::isdigit(c); })) break;
        if (content.size() >= end + 4 + (length.empty() ? 0 : std::stoul(length))) return {head, content.substr(end + 4)};
    }
    return {};
}

static void reply(int file, const Text& status, const Text& page, const Text& more = "") {
    Text answer = "HTTP/1.1 " + status + "\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: " + std::to_string(page.size()) +
                  "\r\nConnection: close\r\nCache-Control: no-store\r\nReferrer-Policy: same-origin\r\nX-Content-Type-Options: nosniff\r\n"
                  "Content-Security-Policy: default-src 'none'; style-src 'unsafe-inline'; form-action 'self'; frame-ancestors 'none'; base-uri 'none'\r\n" +
                  (status.starts_with("401") ? "WWW-Authenticate: Basic realm=\"Jobs\"\r\n" : "") + more + "\r\n" + page;
    for (View rest = answer; !rest.empty();) {
        ssize_t size = send(file, rest.data(), rest.size(), MSG_NOSIGNAL);
        if (size <= 0) return;
        rest.remove_prefix(static_cast<size_t>(size));
    }
}

// Why a request is refused whoever sends it, as an HTTP status, or "". `start` is how every address of the page begins.
static Text refusal(const Door& door, const Texts& head, const Texts& first, const Text& start) {
    const Text host = header(head, "Host"), name = host.substr(0, host.find(':'));
    const bool ours = door.visitor.empty() ? name == "127.0.0.1" || name == "localhost" : name == door.address;
    if (first.size() != 3 || !ours || !first[1].starts_with(start)) return "404 Not Found";  // or another site's name was pointed at us
    return first[0] == "POST" || first[0] == "GET" ? "" : "405 Method Not Allowed";
}

static Text cookie_secret(const Texts& head, const Text& name = "jobs") {
    for (const Text& part : split(header(head, "Cookie"), ';'))
        if (const Text cookie = trim(part); cookie.starts_with(name + "=")) return cookie.substr(name.size() + 1);
    return "";
}

// Who is asking a page that stays open: "" is the administrator, no value is nobody.
static std::optional<Text> signed_in(const Door& door, const Texts& head, bool from_visitor) {
    if (from_visitor && sha256(read_sign_in(header(head, "Authorization")).second) == sha256(door.password)) return "";
    const Text secret = cookie_secret(head), person = secret.empty() ? "" : door.person_of(secret);
    if (person.empty()) return std::nullopt;
    return person;
}

// Turn a sign-in link into a cookie. The page then moves on by itself: after a redirect, a browser that came from
// another site, such as a chat, would not send a SameSite=Strict cookie.
static void sign_in(int file, const Door& door, const Text& secret, bool secure, const Text& more = "") {
    if (door.person_of(secret).empty()) return reply(file, "403 Forbidden", "This sign-in link does not work any more. Run jobs page for a new one.");
    reply(file, "200 OK", "<!DOCTYPE html><meta http-equiv=\"refresh\" content=\"0; url=/\"><title>Jobs</title><a href=\"/\">Continue</a>",
          "Set-Cookie: jobs=" + secret + "; HttpOnly; SameSite=Strict; Path=/" + (secure ? "; Secure" : "") + "\r\n" + more);
}

// Whether a button was pressed on this page itself, and not on another web page. A forwarding web server
// keeps the browser's Origin, which is then the public address.
static bool own_origin(const Door& door, const Texts& head) {
    const Text origin = header(head, "Origin");
    return origin == "http://" + header(head, "Host") || (!origin.empty() && origin == door.public_address());
}

// What a person who is not signed in should do. People reach this computer over SSH at the address the page listens on.
static Text not_signed_in(const Door& door, bool secure) {
    const passwd* account = getpwuid(getuid());
    const Text command = "ssh " + Text(account ? account->pw_name : "jobs") + "@" + door.address + " page";
    const bool company = secure && door.outside_ready && door.outside_ready();
    return fill_page("page/sign-in.html",
                     {{"brand", brand("/")}, {"content", "<h1>Sign in</h1>\n" + Text(company ? "<p><a class=\"button\" href=\"/auth/zoho\">Sign in with Zoho</a></p>\n<p>Or, on" : "<p>On") +
                                      " your computer, run</p>\n<pre class=\"command\"><code>" + as_html(command) +
                                      "</code></pre>\n<p>and open the link it prints. The link works for 12 hours.</p>\n"}});
}

// Sign in with a company account. Only at the public https address, which a web server on this computer forwards.
static void sign_in_outside(int file, const Door& door, const Text& action, const Texts& head, bool secure) {
    if (!secure || !door.sign_in_outside) return reply(file, "404 Not Found", "404 Not Found");
    try {
        const OutsideSignIn next = door.sign_in_outside(action, cookie_secret(head, "jobs_zoho"));
        if (!next.secret.empty())  // the state has done its job
            return sign_in(file, door, next.secret, true, "Set-Cookie: jobs_zoho=; HttpOnly; Secure; SameSite=Lax; Path=/auth/zoho; Max-Age=0\r\n");
        reply(file, "302 Found", "", "Location: " + next.location + "\r\nSet-Cookie: jobs_zoho=" + next.cookie +
                                         "; HttpOnly; Secure; SameSite=Lax; Path=/auth/zoho; Max-Age=600\r\n");
    } catch (const Error& problem) {
        reply(file, "403 Forbidden", fill_page("page/sign-in.html", {{"brand", brand("/")}, {"content", "<h1>Sign in</h1>\n<p class=\"failed\" role=\"alert\">" + as_html(problem.what()) +
                                                                                  "</p>\n<p><a href=\"/\">Start again</a></p>\n"}}));
    }
}

static void answer_one(const Connection& connection, const Door& door, const Text& start, const std::function<Text(const Request&)>& answer) {
    const int file = connection.file;
    auto [head, body] = read_request(file);
    if (head.empty()) return;
    const Texts first = split(head[0], ' ');  // method, address, version
    if (const Text status = refusal(door, head, first, start); !status.empty()) return reply(file, status, status);
    Request request{first[1].substr(start.size()), {}, first[0] == "POST", ""};
    if (!door.visitor.empty()) {
        const bool secure = connection.from_here && header(head, "X-Forwarded-Proto") == "https";  // said by our own web server
        if (request.action.starts_with("sign-in/")) return sign_in(file, door, request.action.substr(8), secure);
        if (request.action == "auth/zoho" || request.action.starts_with("auth/zoho/callback?"))
            return sign_in_outside(file, door, request.action, head, secure);
        const auto person = signed_in(door, head, connection.from_visitor);
        if (!person && connection.from_visitor) return reply(file, "401 Unauthorized", "401 Unauthorized");
        if (!person) return reply(file, "403 Forbidden", not_signed_in(door, secure));
        if (request.pressed && !own_origin(door, head))
            return reply(file, "403 Forbidden", "403 Forbidden");  // sent by another web page
        request.person = *person;
    }
    if (request.pressed) request.form = read_form(body);
    reply(file, "200 OK", answer(request));
}

static void let_in(int listener, const Door& door, std::vector<Connection>& open) {
    sockaddr_in from{};
    socklen_t size = sizeof from;
    const int file = accept4(listener, reinterpret_cast<sockaddr*>(&from), &size, SOCK_CLOEXEC);
    if (file < 0) return;
    Connection connection(file);
    connection.from_visitor = !door.visitor.empty() && from.sin_addr.s_addr == parsed(door.visitor).s_addr;
    connection.from_here = from.sin_addr.s_addr == htonl(INADDR_LOOPBACK);
    if (open.size() == MOST_CONNECTIONS) open.erase(open.begin());
    open.push_back(std::move(connection));
}

void serve_page(const Door& door, const std::function<Text(const Request&)>& answer, const std::function<void(const Text& address)>& ready) {
    const bool stays_open = !door.visitor.empty();
    if (stays_open) parsed(door.visitor);
    const Connection listener(listen_on(door));
    const Text start = stays_open ? "/" : "/" + new_secret() + "/";
    ready("http://" + (stays_open ? door.address : "localhost") + ":" + std::to_string(door.port) + start);
    std::vector<Connection> open;  // browsers open some in advance and leave them silent, so answer whichever speaks
    for (int unused = 0; stays_open || unused < UNUSED_SECONDS;) {
        std::vector<pollfd> waiting = {{listener.file, POLLIN, 0}};
        for (const Connection& connection : open) waiting.push_back({connection.file, POLLIN, 0});
        const int count = poll(waiting.data(), waiting.size(), 1000);
        stop_if_interrupted();  // at least once a second, in case Ctrl-C came just before the wait
        unused = count == 0 ? unused + 1 : 0;
        for (size_t i = open.size(); i > 0; --i) {
            if (!waiting[i].revents) continue;
            answer_one(open[i - 1], door, start, answer);
            open.erase(open.begin() + static_cast<long>(i) - 1);
        }
        if (waiting[0].revents) let_in(listener.file, door, open);
    }
}

}  // namespace jobs
