#include "sandbox.hpp"

#include "process.hpp"

namespace jobs {

static constexpr const char* INSTALLED_PACKAGES = "/var/lib/dpkg/status";
static constexpr const char* MAX_FILE_BYTES = "50000000";  // for the log and the report, the only host files a check can write
static constexpr const char* COPY_THEN_RUN = R"(
cp -a /candidate/. /work/ || exit 1
if [ -d /trusted ]; then cp -a --remove-destination /trusted/. /work/ || exit 1; fi
cd /work && exec "$@"
)";

static fs::path program_file() { return fs::read_symlink("/proc/self/exe"); }

fs::path supplied_file(const fs::path& name) { return program_file().parent_path().parent_path() / name; }

static Text sandbox_file(const char* name) { return (supplied_file("sandbox") / name).string(); }

const Text& runner_digest() {
    static const Text digest = [] {
        Text identity = sha256_of_file(program_file());
        for (const char* name : {"unittest_junit.py", "ignition_junit.py", "automation_studio_junit.py", "passwd"}) identity += sha256_of_file(sandbox_file(name));
        if (fs::exists(INSTALLED_PACKAGES)) identity += sha256_of_file(INSTALLED_PACKAGES);
        return sha256(identity);
    }();
    return digest;
}

static Texts limits(const Check& check, const Text& unit, const fs::path& log) {
    return {"--user", "--wait", "--collect", "--expand-environment=no", "--unit=" + unit,
            "--property=MemoryMax=" + std::to_string(check.memory_mb) + "M",
            "--property=MemorySwapMax=0",
            "--property=TasksMax=" + std::to_string(check.processes),
            "--property=CPUQuota=" + std::to_string(check.cpu_percent) + "%",
            "--property=RuntimeMaxSec=" + std::to_string(check.timeout_seconds),
            "--property=TimeoutStopSec=5",
            Text("--property=LimitFSIZE=") + MAX_FILE_BYTES,
            "--property=LimitCORE=0",
            "--property=StandardOutput=truncate:" + log.string(),
            "--property=StandardError=inherit"};
}

static Texts isolation(const Policy& policy, const fs::path& candidate, const fs::path& report) {
    Texts options = {
        "--unshare-all", "--unshare-user", "--disable-userns", "--uid", "1000", "--gid", "1000", "--die-with-parent", "--new-session",
        "--setenv", "PATH", "/usr/bin", "--setenv", "HOME", "/tmp", "--setenv", "LANG", "C.UTF-8",
        "--ro-bind", "/usr", "/usr",
        "--symlink", "usr/bin", "/bin", "--symlink", "usr/lib", "/lib", "--symlink", "usr/lib64", "/lib64",
        "--ro-bind", "/etc/ld.so.cache", "/etc/ld.so.cache", "--ro-bind", "/etc/alternatives", "/etc/alternatives",
        "--ro-bind", sandbox_file("passwd"), "/etc/passwd",  // one made-up user, so programs can ask who they are
        "--proc", "/proc", "--dev", "/dev", "--tmpfs", "/tmp", "--tmpfs", "/work",
        "--ro-bind", candidate.string(), "/candidate",
        "--ro-bind", sandbox_file("unittest_junit.py"), "/jobs/unittest_junit.py",
        "--ro-bind", sandbox_file("ignition_junit.py"), "/jobs/ignition_junit.py",
        "--ro-bind", sandbox_file("automation_studio_junit.py"), "/jobs/automation_studio_junit.py",
        "--bind", report.string(), "/report.xml"};
    if (policy.trusted_folder) options.insert(options.end(), {"--ro-bind", policy.trusted_folder->string(), "/trusted"});
    for (const Text& folder : policy.read_only) options.insert(options.end(), {"--ro-bind", folder, folder});
    return options;
}

Execution run_sandboxed(const Check& check, const Policy& policy, const Text& unit, const fs::path& candidate,
                        const fs::path& report, const fs::path& log) {
    Text bubblewrap = find_program("bwrap"), systemd_run = find_program("systemd-run");
    if (bubblewrap.empty() || systemd_run.empty()) return {"sandbox unavailable: bwrap and systemd-run are both required", 1};

    Texts command = {systemd_run};
    append(command, limits(check, unit, log));
    // `env -i` matters: bubblewrap's own --clearenv leaves the host environment in /proc/1/environ.
    append(command, Texts{"/usr/bin/env", "-i", bubblewrap});
    append(command, isolation(policy, candidate, report));
    append(command, Texts{"--", "/bin/sh", "-c", COPY_THEN_RUN, "sh"});
    append(command, check.command);

    Result result;
    try {
        result = run(command);
    } catch (...) {
        stop_sandbox(unit);
        throw;
    }
    // The check's output goes to the log, so this holds only systemd's own account.
    static constexpr View MARK = "Finished with result: ";
    for (const Text& line : split(result.err, '\n'))
        if (line.starts_with(MARK)) return {line.substr(MARK.size()), result.exit_code};
    return {"sandbox did not start: " + trim(result.err), result.exit_code};
}

void stop_sandbox(const Text& unit) { run({"systemctl", "--user", "stop", unit + ".service"}); }

}  // namespace jobs
