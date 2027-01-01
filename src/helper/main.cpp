// SPDX-License-Identifier: GPL-3.0-or-later
//
// forklift-helper: the only part of the package installer that runs as root.
// It is started through pkexec and accepts a fixed set of verbs, which it maps
// to pacman invocations. Package names are validated and never reach a shell.
//
// The "pacman" verb exists for paru, which is started with this helper in place of
// sudo. It accepts only the three operations paru uses to install what it built, so
// that one authentication covers a whole build instead of one per step.
//
// "install-file" installs one package file the user downloaded or built. The file is first
// copied to where only root can write, and the copy has to have the checksum the user was
// shown. What pacman then does is held to the packages named with it, and removes none.
//
// "replace-file" does the same for a package that brings files which are there already without
// belonging to any package. They are named one by one, and one that a package owns is refused.
//
// "remove-file" deletes one such file. Both only reach /usr/bin and /usr/local/bin.
//
// One more verb ranks the mirrors with cachyos-rate-mirrors, which takes no arguments.

#include "shared.hpp"

#include "pi/names.hpp"
#include "pi/process.hpp"

#include <cerrno>   // for errno, EINTR
#include <csignal>  // for signal
#include <cstdio>   // for stderr
#include <cstdlib>  // for getenv, mkdtemp, clearenv, setenv

#include <algorithm>     // for all_of, contains, find
#include <array>         // for array
#include <filesystem>    // for path, canonical, is_regular_file
#include <format>        // for format
#include <optional>      // for optional
#include <print>         // for println
#include <ranges>        // for ranges::*
#include <span>          // for span
#include <string>        // for string
#include <string_view>   // for string_view
#include <system_error>  // for error_code, generic_category
#include <utility>       // for pair
#include <vector>        // for vector

#include <fcntl.h>         // for open
#include <sys/sendfile.h>  // for sendfile
#include <sys/stat.h>      // for fstat
#include <sys/wait.h>  // for waitpid, WIFEXITED
#include <unistd.h>    // for fork, setsid, execve, _exit

namespace fs = std::filesystem;
using pi::utils::is_digit;
using pi::utils::is_lower;
using pi::utils::is_package_name;
using pi::utils::is_repo_target;
using namespace std::string_literals;
using namespace std::string_view_literals;

namespace {

constexpr auto kPacman = "/usr/bin/pacman";

// pkexec itself answers 126 and 127 when the user is not let through
constexpr int kRefused    = 2;
constexpr int kNotStarted = 127;

constexpr std::array kParuOperations{"--sync"sv, "--upgrade"sv, "--database"sv};

// besides --noconfirm, which every operation takes
constexpr std::array kParuOptions{
    std::pair{"--sync"sv, "--needed"sv},
    std::pair{"--database"sv, "--asdeps"sv},
    std::pair{"--database"sv, "--asexplicit"sv},
};

using Args      = std::vector<std::string>;
using Arguments = std::span<const std::string_view>;

/// What the helper starts: the program and its argv, argv[0] included.
struct Command {
    const char* program;
    Args args;
    std::string guard{};
    /// A package file that is copied out of the caller's reach and then added to `args`.
    std::string file{};
    std::string sha256{};
    /// Files without a package that make way for the ones in `file`.
    std::vector<fs::path> strays{};
};

/// The folders with programs for everyone. pacman fills the first one and leaves the other alone.
constexpr auto kSystemBin = "/usr/bin"sv;
constexpr auto kLocalBin  = "/usr/local/bin"sv;

constexpr auto is_package_file_name(std::string_view name) noexcept -> bool {
    constexpr auto kMarker = ".pkg.tar"sv;
    const auto marker      = name.rfind(kMarker);
    if (marker == std::string_view::npos || marker == 0) {
        return false;
    }
    const auto ending = name.substr(marker + kMarker.size());
    return ending.empty()
        || (ending.size() > 1 && ending.front() == '.'
            && std::ranges::all_of(ending.substr(1), [](char c) { return is_lower(c) || is_digit(c) || c == 'Z'; }));
}

auto resolve_package_file(std::string_view given) noexcept -> std::optional<std::string> {
    const fs::path path{given};
    if (!path.is_absolute()) {
        return std::nullopt;
    }
    // links and ".." are followed first, so the file that was checked is the one pacman is given
    std::error_code ec{};
    const auto resolved = fs::canonical(path, ec);
    if (ec || !is_package_file_name(resolved.filename().native()) || !fs::is_regular_file(resolved, ec)) {
        return std::nullopt;
    }
    return resolved.native();
}

/// The given path, if it is written as a file right in one of the two folders.
auto stray_path(std::string_view given) noexcept -> std::optional<fs::path> {
    const auto slash = given.rfind('/');
    if (slash == std::string_view::npos) {
        return std::nullopt;
    }
    const auto folder = given.substr(0, slash);
    const auto name   = given.substr(slash + 1);
    const bool known  = folder == kSystemBin || folder == kLocalBin;
    const bool plain  = pi::utils::is_plain_file_name(name)
        && std::ranges::none_of(name, [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7f; });
    return known && plain ? std::optional<fs::path>{given} : std::nullopt;
}

auto usage() noexcept -> std::optional<Args> {
    std::println(stderr, "usage: forklift-helper install <pkg>... | remove <pkg>... | upgrade [left out]... | rate-mirrors | refresh-files\n"
                         "       forklift-helper mark-dependencies <pkg>... | mark-explicit <pkg>...\n"
                         "       forklift-helper replace install|upgrade <removal>... -- <incoming>... -- [target...]\n"
                         "       forklift-helper install-file <sha256> <file> <incoming>...\n"
                         "       forklift-helper replace-file <sha256> <file> <stray>... -- <incoming>...\n"
                         "       forklift-helper remove-file <stray>\n"
                         "       forklift-helper pacman --sync|--upgrade|--database [options] -- <target>...");
    return std::nullopt;
}

auto refuse(std::string_view what, std::string_view value) noexcept -> std::optional<Args> {
    std::println(stderr, "forklift-helper: {} '{}'", what, value);
    return std::nullopt;
}

auto with_package_names(Args args, Arguments names) noexcept -> std::optional<Args> {
    if (names.empty()) {
        return usage();
    }
    args.emplace_back("--");
    for (const auto name : names) {
        if (!is_package_name(name)) {
            return refuse("invalid package name", name);
        }
        args.emplace_back(name);
    }
    return args;
}

auto paru_target(std::string_view operation, std::string_view target) noexcept -> std::optional<std::string> {
    if (operation == "--upgrade"sv) {
        return resolve_package_file(target);
    }
    const bool valid = operation == "--sync"sv ? is_repo_target(target) : is_package_name(target);
    return valid ? std::optional<std::string>{target} : std::nullopt;
}

auto pacman_for_paru(Arguments arguments) noexcept -> std::optional<Args> {
    if (arguments.size() < 3) {
        return usage();
    }
    const auto operation = arguments.front();
    if (!std::ranges::contains(kParuOperations, operation)) {
        return refuse("pacman operation is not allowed:", operation);
    }
    Args args{"pacman", std::string{operation}};

    const auto separator = std::ranges::find(arguments, "--"sv);
    for (const auto option : Arguments{arguments.begin() + 1, separator}) {
        if (option != "--noconfirm"sv && !std::ranges::contains(kParuOptions, std::pair{operation, option})) {
            return refuse("pacman option is not allowed here:", option);
        }
        args.emplace_back(option);
    }
    const Arguments targets{separator == arguments.end() ? separator : separator + 1, arguments.end()};
    if (targets.empty()) {
        return usage();
    }
    args.emplace_back("--");
    for (const auto given : targets) {
        auto target = paru_target(operation, given);
        if (!target) {
            return refuse("invalid target", given);
        }
        args.push_back(std::move(*target));
    }
    return args;
}

auto pacman_args(std::string_view verb, Arguments rest) noexcept -> std::optional<Args> {
    if (verb == "install"sv) {
        return with_package_names({"pacman", "-S", "--noconfirm", "--needed"}, rest);
    }
    if (verb == "mark-dependencies"sv) {
        return with_package_names({"pacman", "-D", "--asdeps"}, rest);
    }
    if (verb == "mark-explicit"sv) {
        return with_package_names({"pacman", "-D", "--asexplicit"}, rest);
    }
    if (verb == "remove"sv) {
        return with_package_names({"pacman", "-Rs", "--noconfirm"}, rest);
    }
    if (verb == "upgrade"sv) {
        Args args{"pacman", "-Syu", "--noconfirm"};
        // the updates to leave out; pacman stops by itself when another one needs them
        for (const auto name : rest) {
            if (!is_package_name(name)) {
                return refuse("invalid package name", name);
            }
            args.insert(args.end(), {"--ignore", std::string{name}});
        }
        return args;
    }
    // downloads the file lists only, the databases that updates are read from stay as they are
    if (verb == "refresh-files"sv && rest.empty()) {
        return Args{"pacman", "-Fy"};
    }
    if (verb == "pacman"sv) {
        return pacman_for_paru(rest);
    }
    return usage();
}

/// The hook that stops pacman when it would do more than was agreed to: install a package that
/// is not one of `incoming`, when there are any, or remove one that is not one of `removals`.
auto guard_for(Arguments removals, Arguments incoming) noexcept -> std::string {
    std::string guard = "[Trigger]\nOperation = Remove\nType = Package\nTarget = *\n";
    for (auto name : removals) {
        guard += std::format("Target = !{}\n", name);
    }
    if (!incoming.empty()) {
        guard += "\n[Trigger]\nOperation = Install\nOperation = Upgrade\nType = Package\nTarget = *\n";
        for (auto name : incoming) {
            guard += std::format("Target = !{}\n", name);
        }
    }
    guard += "\n[Action]\nWhen = PreTransaction\nDescription = The transaction changed. Review it again.\nExec = /usr/bin/false\nAbortOnFail\n";
    return guard;
}

auto install_file(Arguments arguments) noexcept -> std::optional<Command> {
    if (arguments.size() < 3) {
        usage();
        return std::nullopt;
    }
    const auto sha256   = arguments[0];
    const auto incoming = arguments.subspan(2);
    auto file           = resolve_package_file(arguments[1]);
    const bool checksum = sha256.size() == 64 && std::ranges::all_of(sha256, [](char c) { return is_digit(c) || (c >= 'a' && c <= 'f'); });
    if (!checksum || !file || !std::ranges::all_of(incoming, is_package_name)) {
        refuse("invalid package file or name:", arguments[1]);
        return std::nullopt;
    }
    return Command{kPacman, {"pacman", "-U", "--noconfirm", "--"}, guard_for({}, incoming), *std::move(file), std::string{sha256}};
}

auto replace_file(Arguments arguments) noexcept -> std::optional<Command> {
    const auto split = std::ranges::find(arguments, "--"sv);
    if (split == arguments.end() || split - arguments.begin() < 3) {
        usage();
        return std::nullopt;
    }
    std::vector<fs::path> strays;
    for (const auto given : Arguments{arguments.begin() + 2, split}) {
        // pacman takes these as patterns, and this alphabet has none
        auto path = stray_path(given);
        if (!path || !pi::utils::is_safe_name(path->filename().native())) {
            refuse("not a file that can be replaced:", given);
            return std::nullopt;
        }
        strays.push_back(*std::move(path));
    }
    std::vector<std::string_view> rest{arguments.begin(), arguments.begin() + 2};
    rest.insert(rest.end(), split + 1, arguments.end());
    auto command = install_file(rest);
    if (command) {
        command->strays = std::move(strays);
    }
    return command;
}

auto command_for(Arguments arguments) noexcept -> std::optional<Command> {
    if (arguments.size() == 1 && arguments.front() == "rate-mirrors"sv) {
        return Command{helper::kRateMirrors, {"cachyos-rate-mirrors"}};
    }
    if (arguments.empty()) {
        usage();
        return std::nullopt;
    }
    if (arguments.front() == "install-file"sv) {
        return install_file(arguments.subspan(1));
    }
    if (arguments.front() == "replace-file"sv) {
        return replace_file(arguments.subspan(1));
    }
    auto verb    = arguments.front();
    auto targets = arguments.subspan(1);
    Arguments removals, incoming;
    if (verb == "replace"sv) {
        const auto split = std::ranges::find(targets, "--"sv);
        if (targets.size() < 5 || split == targets.end() || split <= targets.begin() + 1) {
            return std::nullopt;
        }
        const auto end = std::find(split + 1, targets.end(), "--"sv);
        if (end == targets.end() || end == split + 1) {
            return std::nullopt;
        }
        verb     = targets.front();
        removals = {targets.begin() + 1, split};
        incoming = {split + 1, end};
        targets  = {end + 1, targets.end()};
        if ((verb != "install"sv && verb != "upgrade"sv) || !std::ranges::all_of(removals, is_package_name)
            || !std::ranges::all_of(incoming, is_package_name)) {
            return std::nullopt;
        }
    }
    auto args = pacman_args(verb, targets);
    if (!args) {
        return std::nullopt;
    }
    // A refresh may introduce removals even when the preview showed none. Exclude only
    // approved literal names from each trigger. The name whitelist forbids glob syntax.
    std::string guard;
    if (!removals.empty() || verb == "upgrade"sv) {
        guard = guard_for(removals, incoming);
        if (!incoming.empty()) {
            args->insert(std::ranges::find(*args, "--"sv), "--ask=4");
        }
    }
    return Command{kPacman, std::move(*args), std::move(guard)};
}

auto program_path(const char* program) noexcept -> std::string {
#ifdef PI_HELPER_TESTING
    // The tests keep stand-ins in one directory.
    if (const char* directory = std::getenv("FORKLIFT_HELPER_BINDIR"); directory != nullptr) {
        return (fs::path{directory} / fs::path{program}.filename()).native();
    }
#endif
    return program;
}

/// Where a path of the system is; the tests keep theirs in a directory.
auto on_disk(const fs::path& path) noexcept -> fs::path {
#ifdef PI_HELPER_TESTING
    if (const char* root = std::getenv("FORKLIFT_HELPER_ROOT"); root != nullptr) {
        return fs::path{root} / path.relative_path();
    }
#endif
    return path;
}

/// Why `stray` must stay; empty when it is a file or a link in its folder that no package owns.
/// Nothing the caller says counts here, and what cannot be found out is a reason too.
auto kept_because(const fs::path& stray) noexcept -> std::string {
    const auto path   = on_disk(stray);
    const auto folder = path.parent_path();
    std::error_code ec;
    if (const auto real = fs::canonical(folder, ec); ec || real != folder) {
        return "its folder is a link or missing";
    }
    struct stat info{};
    if (lstat(path.c_str(), &info) != 0 || (!S_ISREG(info.st_mode) && !S_ISLNK(info.st_mode))) {
        return "it is not a file";
    }
    // an answer that does not name pacman itself is not the whole list
    const auto owned = pi::utils::run({program_path(kPacman), "-Qlq"}, {.timeout = std::chrono::seconds{60}});
    if (!owned.ok()) {
        return "pacman did not list the files of the packages";
    }
    bool complete = false;
    for (const auto part : owned.output | std::views::split('\n')) {
        const std::string_view line{part};
        complete = complete || line == kPacman;
        if (line.substr(line.rfind('/') + 1) != stray.filename().native()) {
            continue;
        }
        // /usr/sbin and /bin are links to /usr/bin
        if (line == stray.native() || fs::canonical(on_disk(line).parent_path(), ec) == folder) {
            return "it belongs to a package";
        }
    }
    return complete ? std::string{} : "pacman did not list the files of the packages";
}

auto remove_stray(const fs::path& stray) noexcept -> bool {
    if (unlink(on_disk(stray).c_str()) != 0) {
        std::println(stderr, "{} could not be deleted: {}", stray.native(), std::generic_category().message(errno));
        return false;
    }
    std::println("Deleted {}", stray.native());
    return true;
}

/// pacman is at work: a file may be about to get an owner.
auto pacman_busy() noexcept -> bool {
    const auto path = pi::utils::run({program_path("/usr/bin/pacman-conf"), "DBPath"}, {.timeout = std::chrono::seconds{10}});
    const fs::path folder{path.output.substr(0, path.output.find('\n'))};
    std::error_code ec;
    return !path.ok() || !folder.is_absolute() || fs::exists(folder / "db.lck", ec) || ec;
}

auto plain_environment() noexcept -> bool {
#ifdef PI_HELPER_TESTING
    return true;
#else
    return clearenv() == 0 && setenv("PATH", "/usr/bin", 1) == 0;
#endif
}

auto remove_file(Arguments arguments) noexcept -> int {
    if (arguments.size() != 1) {
        usage();
        return kRefused;
    }
    const auto stray = stray_path(arguments.front());
    if (!stray) {
        refuse("not a file that can be removed:", arguments.front());
        return kRefused;
    }
    if (!plain_environment()) {
        return kNotStarted;
    }
    std::println(stderr, "{}remove-file {}", helper::kStarted, stray->native());
    if (pacman_busy()) {
        std::println(stderr, "pacman is running. Try again when it is done.");
        return kRefused;
    }
    if (const auto reason = kept_because(*stray); !reason.empty()) {
        std::println(stderr, "{} was not deleted: {}.", stray->native(), reason);
        return kRefused;
    }
    return remove_stray(*stray) ? 0 : 1;
}

// The one-shot rule lives in a private directory. It only ever executes /usr/bin/false.
struct Guard {
    std::string dir, file;
    ~Guard() {
        if (!file.empty() && unlink(file.c_str()) != 0 && errno != ENOENT) {
            std::perror("unlink");
        }
        if (!dir.empty() && rmdir(dir.c_str()) != 0) {
            std::perror("rmdir");
        }
    }

    bool prepare(Command& command) {
#ifdef PI_HELPER_TESTING
        char path[] = "/tmp/forklift-XXXXXX";
#else
        char path[] = "/run/forklift-XXXXXX";
#endif
        if (!plain_environment()) {
            return false;
        }
        // --hookdir suppresses pacman's implicit default. Restore the resolved policy,
        // including an administrator's alternate HookDir, without trusting GUI paths.
        auto hooks = pi::utils::run({program_path("/usr/bin/pacman-conf"), "HookDir"}, {.timeout = std::chrono::seconds{10}});
        if (!hooks.ok() || hooks.output.empty() || !mkdtemp(path)) {
            return false;
        }
        dir          = path;
        file         = dir + "/00-" + fs::path{dir}.filename().native() + ".hook";
        auto* stream = std::fopen(file.c_str(), "wx");
        if (!stream) {
            return false;
        }
        const auto written = std::fwrite(command.guard.data(), 1, command.guard.size(), stream);
        if (std::fclose(stream) != 0 || written != command.guard.size()) {
            return false;
        }
        Args dirs;
        for (auto part : hooks.output | std::views::split('\n')) {
            const std::string_view name{part};
            if (name.empty()) {
                continue;
            }
            std::error_code ec;
            if (fs::is_directory(name, ec)) {
                dirs.insert(dirs.end(), {"--hookdir", std::string{name}});
            } else if (ec != std::errc::no_such_file_or_directory) {
                return false;
            }
        }
        dirs.insert(dirs.end(), {"--hookdir", dir});
        command.args.insert_range(std::ranges::find(command.args, "--"sv), dirs);
        return true;
    }
};

/// The copy of a package file that pacman is given. Whoever called can change the file it was
/// made from at any time, but not the copy, so what is checked is what gets installed.
struct Staged {
    std::string dir, file;
    ~Staged() {
        if (!file.empty() && unlink(file.c_str()) != 0 && errno != ENOENT) {
            std::perror("unlink");
        }
        if (!dir.empty() && rmdir(dir.c_str()) != 0) {
            std::perror("rmdir");
        }
    }

    bool prepare(Command& command) {
        // not /run, which is in memory: packages can be large
#ifdef PI_HELPER_TESTING
        char path[] = "/tmp/forklift-XXXXXX";
#else
        char path[] = "/var/tmp/forklift-XXXXXX";
#endif
        // the name was resolved before; a link that took its place since is not followed, and a
        // pipe does not block
        const Descriptor source{open(command.file.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC)};
        struct stat info{};
        if (source.fd < 0 || fstat(source.fd, &info) != 0 || !S_ISREG(info.st_mode) || !mkdtemp(path)) {
            return false;
        }
        dir  = path;
        file = dir + "/package.pkg.tar";
        const Descriptor target{open(file.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600)};
        if (target.fd < 0 || !copy(source.fd, target.fd, info.st_size)) {
            return false;
        }
        // a program of its own: a library for this would come with many others, all running as root
        const auto sum = pi::utils::run({program_path("/usr/bin/sha256sum"), file});
        if (!sum.ok() || !sum.output.starts_with(command.sha256 + ' ')) {
            return false;
        }
        command.args.push_back(file);
        return true;
    }

 private:
    struct Descriptor {
        int fd;
        explicit Descriptor(int opened) : fd(opened) { }
        Descriptor(const Descriptor&)                    = delete;
        auto operator=(const Descriptor&) -> Descriptor& = delete;
        ~Descriptor() {
            if (fd >= 0) {
                close(fd);
            }
        }
    };

    /// No more than `size` bytes: a file that keeps growing must not fill the disk.
    static bool copy(int source, int target, off_t size) {
        while (size > 0) {
            const auto copied = sendfile(target, source, nullptr, static_cast<std::size_t>(std::min<off_t>(size, 1 << 30)));
            if (copied < 0 && errno == EINTR) {
                continue;
            }
            if (copied <= 0) {
                return false;
            }
            size -= copied;
        }
        return true;
    }
};

// TODO(vnepogodin): also gucc function
auto c_strings(std::span<std::string> strings) noexcept -> std::vector<char*> {
    auto pointers = strings
        | std::ranges::views::transform([](std::string& text) { return text.data(); })
        | std::ranges::to<std::vector<char*>>();
    pointers.push_back(nullptr);
    return pointers;
}

[[noreturn]] void exec_in_own_session(const char* program, char* const* argv, char* const* envp) noexcept {
    // out of reach of the caller's terminal and of a signal to its process group
    if (setsid() < 0) {
        std::println(stderr, "forklift-helper: cannot start a session: {}", std::generic_category().message(errno));
        _exit(kNotStarted);
    }
    execve(program, argv, envp);
    std::println(stderr, "forklift-helper: cannot run {}: {}", program, std::generic_category().message(errno));
    _exit(kNotStarted);
}

auto exit_status_of(pid_t child) noexcept -> int {
    int status{};
    while (waitpid(child, &status, 0) < 0) {
        if (errno != EINTR) {
            return kNotStarted;
        }
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}

auto run(Command& command) noexcept -> int {
    // TODO(vnepogodin): copy gucc code into here for now
    Guard guard;
    if (!command.guard.empty() && !guard.prepare(command)) {
        std::println(stderr, "Cannot verify package changes. Review the transaction again.");
        return kRefused;
    }
    Staged staged;
    if (!command.file.empty() && !staged.prepare(command)) {
        std::println(stderr, "The package file could not be copied, or it is not the one that was reviewed.");
        return kRefused;
    }
    for (const auto& stray : command.strays) {
        if (const auto reason = kept_because(stray); !reason.empty()) {
            std::println(stderr, "{} is not replaced: {}.", stray.native(), reason);
            return kRefused;
        }
        if (stray.parent_path() == kSystemBin) {
            command.args.insert_range(std::ranges::find(command.args, "--"sv), Args{"--overwrite", stray.relative_path().native()});
        }
    }
    std::array environment{"PATH=/usr/bin"s, "LC_ALL=C.UTF-8"s};
    auto& args         = command.args;
    const auto program = program_path(command.program);
    // the app tells a refused authentication by the absence of this line
    std::println(stderr, "{}{}", helper::kStarted, args | std::ranges::views::join_with(' ') | std::ranges::to<std::string>());
    const auto argv = c_strings(args);
    const auto envp = c_strings(environment);

    // pacman goes on when whoever reads its output is gone
    std::signal(SIGPIPE, SIG_IGN);

    // the app starts as a process group leader, which cannot start a session
    const pid_t child = fork();
    if (child < 0) {
        std::println(stderr, "forklift-helper: cannot fork: {}", std::generic_category().message(errno));
        return kNotStarted;
    }
    if (child == 0) {
        exec_in_own_session(program.c_str(), argv.data(), envp.data());
    }
    // Ctrl+C in a terminal does not reach pacman, so this must not end before it either
    std::signal(SIGINT, SIG_IGN);
    const int status = exit_status_of(child);
    if (status != 0) {
        return status;
    }
    // pacman does not touch this folder, and a file in it would be started instead of the new one
    bool removed = true;
    for (const auto& stray : command.strays) {
        if (stray.parent_path() == kLocalBin) {
            removed = remove_stray(stray) && removed;
        }
    }
    return removed ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
    const auto arguments = std::span{argv, static_cast<std::size_t>(argc)}
        | std::ranges::views::drop(1)
        | std::ranges::to<std::vector<std::string_view>>();

    if (!arguments.empty() && arguments.front() == "remove-file"sv) {
        return remove_file(Arguments{arguments}.subspan(1));
    }
    auto command = command_for(arguments);
    return command ? run(*command) : kRefused;
}
