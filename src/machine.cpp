#include "machine.hpp"

#include <pwd.h>
#include <unistd.h>

#include <cmath>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <thread>

#include "process.hpp"
#include "store.hpp"

namespace jobs {

static constexpr double GIGABYTE = 1 << 30;
static constexpr std::time_t TWO_DAYS = 2 * 24 * 60 * 60;

Text host_name() {
    char name[256] = {};
    gethostname(name, sizeof name - 1);
    return name;
}

static Finding compare(const Text& subject, double found, double minimum, const Text& unit) {
    auto amount = [&](double number) { return std::to_string(std::lround(number)) + " " + unit; };
    const double almost = 0.9;  // a computer sold with 16 GB reports a little less
    if (found >= minimum * almost) return {Finding::GOOD, subject, amount(found), "", true};
    return {Finding::PROBLEM, subject, amount(found), "Jobs needs at least " + amount(minimum) + ".", true};
}

// Not a list of versions to look up, but a real test run with everything that protects it.
static Finding try_sandbox() {
    TemporaryFolder temporary;
    const fs::path report = temporary.path / "report", log = temporary.path / "log";
    for (const fs::path& file : {report, log}) write_file(file, "");
    fs::create_directories(temporary.path / "code");
    Execution done = run_sandboxed({.name = "try", .command = {"/usr/bin/true"}, .timeout_seconds = 20}, {}, "jobs-try-" + std::to_string(getpid()),
                                   temporary.path / "code", report, log);
    if (done.ended == "success") return {Finding::GOOD, "Protected test runs", "Working", ""};
    return {Finding::PROBLEM, "Protected test runs", "Not working: " + done.ended + " " + trim(read_file(log)),
            "Install systemd 254 or later and bubblewrap 0.8 or later. On Ubuntu, also allow bubblewrap in AppArmor, as the README explains."};
}

static Finding signing_in() {
    for (const char* service : {"ssh", "sshd", "ssh.socket"})
        if (run({"systemctl", "is-active", "--quiet", service}).exit_code == 0) return {Finding::GOOD, "Signing in over SSH", "Working", ""};
    return {Finding::PROBLEM, "Signing in over SSH", "No SSH server is running", "Only needed for other people. Run: sudo apt install openssh-server"};
}

static Finding after_logging_out() {
    const passwd* user = getpwuid(getuid());
    const Text name = user ? user->pw_name : "", subject = "Test runs while you are logged out";
    if (fs::exists(fs::path("/var/lib/systemd/linger") / name)) return {Finding::GOOD, subject, "Working", ""};
    return {Finding::PROBLEM, subject, "Not working", "Only needed for other people. Run: loginctl enable-linger " + name};
}

// The last backup on record, if it was made within the last two days.
static Finding backing_up(const fs::path& home) {
    Store store(home / "jobs.sqlite");
    Text last;
    for (const Row& row : store.activity("")) if (row.at("action") == "backup") last = row.at("at");
    std::tm when = {};
    std::istringstream text(last);
    text >> std::get_time(&when, "%Y-%m-%d %H:%M:%S");
    if (!text.fail() && timegm(&when) + TWO_DAYS > std::time(nullptr)) return {Finding::GOOD, "Backup", "Last made " + last + " UTC", ""};
    return {Finding::PROBLEM, "Backup", "No backup in the last 2 days", "Run jobs backup FOLDER every night. The README explains how, under Backups."};
}

std::vector<Finding> inspect_machine(const fs::path& home) {
    const double memory = static_cast<double>(sysconf(_SC_PHYS_PAGES)) * static_cast<double>(sysconf(_SC_PAGE_SIZE)) / GIGABYTE;
    return {try_sandbox(), signing_in(), after_logging_out(),
            compare("Processor", std::thread::hardware_concurrency(), 2, "cores"),
            compare("Memory", memory, 4, "GB memory"),
            compare("Disk", static_cast<double>(fs::space(home).available) / GIGABYTE, 20, "GB free"), backing_up(home)};
}

}  // namespace jobs
