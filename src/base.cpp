#include "base.hpp"

#include <fcntl.h>
#include <openssl/sha.h>
#include <sys/file.h>
#include <sys/random.h>
#include <unistd.h>

#include <algorithm>
#include <fstream>
#include <sstream>

namespace jobs {

Texts split(View text, char separator) {
    Texts parts;
    size_t start = 0;
    for (size_t end; (end = text.find(separator, start)) != View::npos; start = end + 1)
        parts.emplace_back(text.substr(start, end - start));
    parts.emplace_back(text.substr(start));
    return parts;
}

Text join(const Texts& parts, View separator) {
    Text joined;
    for (const Text& part : parts) {
        if (&part != &parts.front()) joined += separator;
        joined += part;
    }
    return joined;
}

Text trim(View text) {
    const char* blank = " \t\r\n";
    size_t start = text.find_first_not_of(blank);
    return start == View::npos ? "" : Text(text.substr(start, text.find_last_not_of(blank) - start + 1));
}

bool is_word(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || static_cast<unsigned char>(c) >= 0x80;
}

void require_simple_name(View name) {
    auto allowed = [](char c) { return is_word(c) && static_cast<unsigned char>(c) < 0x80; };
    bool valid = !name.empty() && allowed(name[0]) && name[0] != '_' &&
                 std::ranges::all_of(name, [&](char c) { return allowed(c) || c == '-'; });
    if (!valid) throw Error("'" + Text(name) + "' is not a valid name: use letters, digits, dash and underscore");
}

void require_run_number(View number) {
    if (number.empty() || number.size() > 18 || !std::ranges::all_of(number, [](unsigned char c) { return std::isdigit(c); }))
        throw Error("'" + Text(number) + "' is not a run number");
}

Text read_file(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file || fs::is_directory(path)) throw Error("cannot read " + path.string());
    std::ostringstream content;
    content << file.rdbuf();
    return std::move(content).str();
}

void write_file(const fs::path& path, View content) {
    std::ofstream file(path, std::ios::binary);
    file.write(content.data(), static_cast<std::streamsize>(content.size()));
    if (!file.flush()) throw Error("cannot write " + path.string());
}

TemporaryFolder::TemporaryFolder() {
    Text name = (fs::temp_directory_path() / "jobs-XXXXXX").string();
    if (!mkdtemp(name.data())) throw Error("cannot create a temporary folder");
    path = name;
}

TemporaryFolder::~TemporaryFolder() {
    std::error_code ignored;
    fs::remove_all(path, ignored);
}

Text to_hex(View bytes) {
    Text hex;
    hex.reserve(bytes.size() * 2);
    for (unsigned char byte : bytes) {
        hex += "0123456789abcdef"[byte >> 4];
        hex += "0123456789abcdef"[byte & 15];
    }
    return hex;
}

Text from_hex(View hex) {
    Text bytes;
    for (size_t i = 0; i + 1 < hex.size(); i += 2) bytes += static_cast<char>(std::stoi(Text(hex.substr(i, 2)), nullptr, 16));
    return bytes;
}

static const unsigned char* data(View content) { return reinterpret_cast<const unsigned char*>(content.data()); }

Text sha1(View content) {
    unsigned char digest[SHA_DIGEST_LENGTH];
    SHA1(data(content), content.size(), digest);
    return {reinterpret_cast<char*>(digest), sizeof digest};
}

Text sha256(View content) {
    unsigned char digest[SHA256_DIGEST_LENGTH];
    SHA256(data(content), content.size(), digest);
    return to_hex({reinterpret_cast<char*>(digest), sizeof digest});
}

Text sha256_of_file(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) throw Error("cannot read " + path.string());
    SHA256_CTX state;
    SHA256_Init(&state);
    char chunk[65536];  // so that a large file does not fill the memory
    while (file.read(chunk, sizeof chunk) || file.gcount() > 0) SHA256_Update(&state, chunk, static_cast<size_t>(file.gcount()));
    unsigned char digest[SHA256_DIGEST_LENGTH];
    SHA256_Final(digest, &state);
    return to_hex({reinterpret_cast<char*>(digest), sizeof digest});
}

FileLock::FileLock(const fs::path& path, bool wait) : file_(open(path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600)) {
    if (file_ < 0) throw Error("cannot open the lock " + path.string());
    held_ = flock(file_, LOCK_EX | (wait ? 0 : LOCK_NB)) == 0;
    if (wait && !held_) {
        close(file_);
        throw Error("interrupted while waiting for another command");
    }
}

FileLock::~FileLock() { close(file_); }

Text new_secret() {
    Text bytes(16, '\0');
    if (getrandom(bytes.data(), bytes.size(), 0) != std::ssize(bytes)) throw Error("cannot make a secret");
    return to_hex(bytes);
}

}  // namespace jobs
