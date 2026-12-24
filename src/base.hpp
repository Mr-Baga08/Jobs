// Small tools that every part uses: text, files, hashes, locks and the one error type.
#pragma once
#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace jobs {

namespace fs = std::filesystem;
using Text = std::string;
using View = std::string_view;
using Texts = std::vector<Text>;

struct Error : std::runtime_error {
    using std::runtime_error::runtime_error;
};

Texts split(View text, char separator);
Text join(const Texts& parts, View separator);
Text trim(View text);
void append(Texts& texts, const auto& more) { texts.insert(texts.end(), more.begin(), more.end()); }
bool is_word(char c);  // a letter, digit, underscore or part of a non-English character
void require_simple_name(View name);
void require_run_number(View number);  // digits only, and not more than a run number can have

Text read_file(const fs::path& path);
void write_file(const fs::path& path, View content);

// A folder that disappears when it goes out of scope.
struct TemporaryFolder {
    TemporaryFolder();
    ~TemporaryFolder();
    TemporaryFolder(const TemporaryFolder&) = delete;
    fs::path path;
};

Text sha1(View content);    // 20 raw bytes, the way Git names objects
Text sha256(View content);  // as hex
Text sha256_of_file(const fs::path& path);
Text to_hex(View bytes);
Text from_hex(View hex);
Text new_secret();  // 32 characters that nobody can guess

// Holds a lock until it goes out of scope, even if the process is killed.
class FileLock {
public:
    explicit FileLock(const fs::path& path, bool wait = true);
    ~FileLock();
    FileLock(const FileLock&) = delete;
    bool held() const { return held_; }

private:
    int file_;
    bool held_;
};

}  // namespace jobs
