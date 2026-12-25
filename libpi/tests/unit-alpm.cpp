// SPDX-License-Identifier: GPL-3.0-or-later
#include "pi/alpm.hpp"
#include "test_alpm_db.hpp"

#include <algorithm>
#include <map>
#include <string>
#include <utility>
#include <vector>

using namespace std::string_view_literals;

namespace {

constexpr auto kDependencyLookupConfig = R"([search]
Usage = Search
[mixed]
Usage = Install Sync
Usage = Upgrade
[default]
)"sv;

constexpr auto kUnknownUsageConfig = R"([core]
Usage = Search Bogus
)"sv;

struct InstalledDb : pi::tests::AlpmDb {
    InstalledDb() {
        local({
            .name         = "foo",
            .version      = "1.0-1",
            .description  = "The foo package",
            .url          = "https://example.org/foo",
            .licenses     = "GPL-3.0-or-later",
            .depends      = "bar>=1",
            .install_size = 1024,
            .build_date   = 1699999900,
            .install_date = 1700000000,
        });
        local({.name = "bar", .version = "2.0-1", .depends = "glibc", .install_date = 1700000100});
        config.ignore_pkg = {"bar"};
    }
};

}  // namespace

TEST_CASE("vercmp")
{
    CHECK(pi::alpm::vercmp("10", "10-1") == 0);
    CHECK(pi::alpm::vercmp("10-2", "10") == 0);
    CHECK(pi::alpm::vercmp("10-1", "10-2") < 0);
    CHECK(pi::alpm::vercmp("1.9.3-2", "1.10.2-1") < 0);
    CHECK(pi::alpm::vercmp("1:0.1-1", "9.9-1") > 0);
    CHECK(pi::alpm::vercmp("1.0", "1.0") == 0);
    CHECK(pi::alpm::vercmp("1.0a", "1.0") < 0);
}

TEST_CASE("for_each_package")
{
    const InstalledDb db;
    const auto handle = pi::alpm::Handle::open(db.config);
    REQUIRE(handle);
    std::vector<std::string> names;
    handle->for_each_package([&](const pi::alpm::PackageView& pkg) {
        names.emplace_back(pkg.name);
        CHECK_EQ(pkg.repo, pi::alpm::kLocal);
        if (pkg.name == "bar") {
            CHECK(pkg.ignored);
            return;
        }
        CHECK_EQ(pkg.version, "1.0-1");
        CHECK_EQ(pkg.installed_version, "1.0-1");
        CHECK_EQ(pkg.description, "The foo package");
        CHECK_EQ(pkg.url, "https://example.org/foo");
        CHECK_EQ(pkg.depends.to<std::vector<std::string>>(), std::vector<std::string>{"bar"});
        CHECK_EQ(pkg.licenses.to<std::vector<std::string>>(), std::vector<std::string>{"GPL-3.0-or-later"});
        CHECK_EQ(pkg.install_size, 1024);
        CHECK_EQ(pkg.build_date, 1699999900);
        CHECK_EQ(pkg.install_date, 1700000000);
        CHECK_FALSE(pkg.ignored);
        CHECK_FALSE(pkg.upgradable);
    });
    std::ranges::sort(names);
    CHECK_EQ(names, std::vector<std::string>{"bar", "foo"});
}

TEST_CASE("the first sync repository wins and foreign packages follow")
{
    InstalledDb db;
    db.repo("preferred", {{.name = "foo", .version = "2-1", .depends = "bar", .build_date = 1700000200}});
    db.repo("fallback", {{.name = "foo", .version = "3-1", .depends = "bar"}});
    const auto handle = pi::alpm::Handle::open(db.config);
    REQUIRE(handle);
    std::vector<std::string> names;
    handle->for_each_package([&](const pi::alpm::PackageView& pkg) {
        names.emplace_back(pkg.name);
        if (pkg.name == "foo") {
            CHECK_EQ(pkg.repo, "preferred");
            CHECK_EQ(pkg.version, "2-1");
            CHECK_EQ(pkg.installed_version, "1.0-1");
            CHECK_EQ(pkg.build_date, 1700000200);
            CHECK_EQ(pkg.install_date, 1700000000);
            CHECK(pkg.upgradable);
        } else {
            CHECK(pkg.repo == pi::alpm::kLocal);
            CHECK_EQ(pkg.build_date, 0);
            CHECK_EQ(pkg.install_date, 1700000100);
        }
    });
    CHECK_EQ(names, std::vector<std::string>{"foo", "bar"});
}

TEST_CASE("catalog keeps the recorded install source independent of the sync winner") {
    pi::tests::AlpmDb db;
    db.local({.name = "moved", .installed_repo = "fallback"});
    db.local({.name = "foreign", .installed_repo = "Retired-Repo"});
    db.local({.name = "untagged"});
    db.repo("preferred", {{.name = "moved"}, {.name = "untagged"}, {.name = "new"}});
    db.repo("fallback", {{.name = "moved"}});

    const auto handle = pi::alpm::Handle::open(db.config);
    REQUIRE(handle);
    using Sources = std::map<std::string, std::pair<std::string, std::string>>;
    Sources actual;
    handle->for_each_package([&](const pi::alpm::PackageView& pkg) {
        REQUIRE(actual.try_emplace(std::string{pkg.name}, pkg.repo, pkg.installed_repo).second);
    });
    Sources expected{{"moved", {"preferred", ""}}, {"foreign", {"local", ""}},
        {"untagged", {"preferred", ""}}, {"new", {"preferred", ""}}};
#if defined(PI_HAVE_ALPM_INSTALLED_DB) && PI_HAVE_ALPM_INSTALLED_DB
    expected.at("moved").second   = "fallback";
    expected.at("foreign").second = "Retired-Repo";
#endif
    CHECK_EQ(actual, expected);
}

TEST_CASE("install reasons, orphans and groups")
{
    pi::tests::AlpmDb db;
    db.local({.name = "app", .depends = "direct\nvirtual>=2\nlibold.so=2-64", .optdepends = "extra: Audio", .groups = "stale"});
    db.local({.name = "direct", .dependency = true});
    db.local({.name = "provider", .provides = "virtual=2", .dependency = true});
    // provides what an installed package needs, but not in the version it needs
    db.local({.name = "outdated", .provides = "libold.so=1-64", .dependency = true});
    db.local({.name = "extra", .dependency = true});
    db.local({.name = "leftover", .depends = "below", .dependency = true});
    db.local({.name = "below", .dependency = true});
    db.local({.name = "chosen", .groups = "tools\nsuite"});
    db.repo("core", {{.name = "app", .groups = "suite"}, {.name = "available", .groups = "suite"}});
    const auto handle = pi::alpm::Handle::open(db.config);
    REQUIRE(handle);

    using Names = std::vector<std::string>;
    Names dependencies, orphans;
    std::map<std::string, Names> groups;
    handle->for_each_package([&](const pi::alpm::PackageView& pkg) {
        if (pkg.dependency) {
            dependencies.emplace_back(pkg.name);
        }
        if (pkg.orphan) {
            orphans.emplace_back(pkg.name);
        }
        if (auto names = pkg.groups.to<Names>(); !names.empty()) {
            groups.emplace(pkg.name, std::move(names));
        }
    });
    std::ranges::sort(dependencies);
    std::ranges::sort(orphans);
    CHECK_EQ(dependencies, Names{"below", "direct", "extra", "leftover", "outdated", "provider"});
    // like pacman -Qdt: "below" is still needed by the orphan above it
    CHECK_EQ(orphans, Names{"leftover", "outdated"});
    CHECK_EQ(groups, std::map<std::string, Names>{{"app", {"suite"}}, {"available", {"suite"}}, {"chosen", {"tools", "suite"}}});

    Names needs;
    handle->for_each_need([&](std::string_view package, std::string_view needer, bool optional) {
        needs.push_back(std::string{needer} + (optional ? " would like " : " needs ") + std::string{package});
    });
    std::ranges::sort(needs);
    CHECK_EQ(needs, Names{"app needs direct", "app needs provider", "app would like extra", "leftover needs below"});

    Names provided;
    handle->for_each_provision([&](std::string_view name) { provided.emplace_back(name); });
    CHECK(std::ranges::contains(provided, "virtual"sv));
    CHECK(std::ranges::contains(provided, "direct"sv));
    CHECK_FALSE(std::ranges::contains(provided, "available"sv));
}

TEST_CASE("files of installed packages")
{
    pi::tests::AlpmDb db;
    db.local({.name = "one", .files = "usr/\nusr/bin/\nusr/bin/one"});
    db.local({.name = "two", .files = "usr/bin/two"});
    const auto handle = pi::alpm::Handle::open(db.config);
    REQUIRE(handle);

    std::vector<std::string> files;
    handle->for_each_installed_file([&](std::string_view file, std::string_view package) { files.push_back(std::string{package} + ':' + std::string{file}); });
    std::ranges::sort(files);
    CHECK_EQ(files, std::vector<std::string>{"one:usr/", "one:usr/bin/", "one:usr/bin/one", "two:usr/bin/two"});
}

TEST_CASE("TextList")
{
    CHECK(pi::alpm::TextList<const char>{}.to<std::vector<std::string>>().empty());

    std::vector<std::string> depends;
    {
        pi::tests::AlpmDb db;
        db.local({.name = "app", .depends = "zlib>=1\nacl\nlibpng"});
        const auto handle = pi::alpm::Handle::open(db.config);
        REQUIRE(handle);
        handle->for_each_package([&](const pi::alpm::PackageView& pkg) {
            depends = pkg.depends.to<std::vector<std::string>>();
        });
    }
    CHECK_EQ(depends, std::vector<std::string>{"zlib", "acl", "libpng"});
}

TEST_CASE("unsatisfied")
{
    InstalledDb db;
    db.local({.name = "local-provider", .provides = "renderer"});
    db.repo("extra", {{.name = "foo-alternative", .provides = "foo=2"}});
    const auto handle = pi::alpm::Handle::open(db.config);
    REQUIRE(handle);
    const std::vector<std::string> depends{"bar", "bar>=2", "bar>=3", "foo>=2", "renderer", "renderer>=1", "nope"};
    CHECK_EQ(handle->unsatisfied(depends), std::vector<std::string>{"bar>=3", "renderer>=1", "nope"});
}

TEST_CASE("unsatisfied honors AssumeInstalled versions")
{
    pi::tests::AlpmDb db;
    db.config.assume_installed = {"virtual=2", "unversioned"};
    const auto handle = pi::alpm::Handle::open(db.config);
    REQUIRE(handle);
    const std::vector<std::string> depends{"virtual>=2", "virtual>2", "unversioned", "unversioned>=1"};
    CHECK_EQ(handle->unsatisfied(depends), std::vector<std::string>{"virtual>2", "unversioned>=1"});
}

TEST_CASE("a database that cannot be opened")
{
    const auto handle = pi::alpm::Handle::open({.db_path = "relative/path", .repos = {}, .ignore_pkg = {}, .ignore_group = {}});
    REQUIRE_FALSE(handle);
    CHECK_FALSE(handle.error().context.empty());
}

TEST_CASE("repository usage limits dependency resolution to install-enabled databases")
{
    pi::tests::AlpmDb db;
    db.repo("search", {{.name = "search-pkg"}});
    db.repo("mixed", {{.name = "mixed-pkg"}});
    db.repo("default", {{.name = "default-pkg"}});
    auto config       = pi::pacman_conf::parse(kDependencyLookupConfig);
    config.db_path    = db.config.db_path;
    const auto handle = pi::alpm::Handle::open(config);
    REQUIRE(handle);
    const std::vector<std::string> deps{"search-pkg", "mixed-pkg", "default-pkg"};
    CHECK_EQ(handle->unsatisfied(deps), std::vector<std::string>{"search-pkg"});
}

TEST_CASE("opening a config propagates invalid settings")
{
    pi::tests::AlpmDb db;
    SECTION("unknown usage")
    {
        db.config         = pi::pacman_conf::parse(kUnknownUsageConfig);
        db.config.db_path = db.root.path().native();
        const auto handle = pi::alpm::Handle::open(db.config);
        REQUIRE_FALSE(handle);
        CHECK(handle.error().context.contains("Bogus"));
    }
    SECTION("invalid AssumeInstalled")
    {
        db.config.assume_installed = {"=1"};
        const auto handle          = pi::alpm::Handle::open(db.config);
        REQUIRE_FALSE(handle);
        CHECK(handle.error().context.contains("AssumeInstalled"));
    }
    SECTION("missing RootDir")
    {
        db.config.root_dir = (db.root.path() / "missing").native();
        CHECK_FALSE(pi::alpm::Handle::open(db.config));
    }
}

TEST_CASE("failed repository registration")
{
    pi::tests::AlpmDb db;
    db.config.repos   = {"extra", "extra"};
    const auto handle = pi::alpm::Handle::open(db.config);
    REQUIRE_FALSE(handle);
    CHECK(handle.error().context.contains("extra"));
}

TEST_CASE("open accepts a fresh database directory")
{
    const pi::tests::TempRoot root{"pi-alpm"};
    pi::pacman_conf::Config config;
    config.db_path = root.path().native();
    CHECK(pi::alpm::Handle::open(config));
}

TEST_CASE("checkupdates database follows local directory symlink")
{
    pi::tests::AlpmDb db;
    const auto updates = db.root.path() / "updates";
    REQUIRE(std::filesystem::create_directory(updates));
    std::filesystem::create_directory_symlink("../local", updates / "local");
    db.config.db_path = updates.native();
    CHECK(pi::alpm::Handle::open(db.config));
}

TEST_CASE("preview plans conflicts and optional providers against the resulting package set") {
    using pi::alpm::Operation;
    using Names = std::vector<std::string>;
    pi::tests::AlpmDb db;
    db.local({.name = "old", .provides = "sound=2", .conflicts = "app"});
    db.local({.name = "driver", .provides = "capture"});
    db.local({.name = "other", .provides = "installed"});
    db.config.assume_installed = {"assumed=2"};
    db.repo("core", {
                        {.name = "app", .depends = "driver>=2", .optdepends = "sound>=2: Audio\ncapture\ninstalled\nassumed>=1\ndriver\nmissing\ncodec"},
                        {.name = "driver", .version = "2-1"},
                        {.name = "codec", .provides = "sound=3\ncapture"},
                        {.name = "assumed"},
                        {.name = "installed"},
                    });
    const auto lock = db.root.path() / "db.lck";
    REQUIRE(pi::file_utils::write_file(lock.native(), "busy"));
    auto handle = pi::alpm::Handle::open(db.config);
    REQUIRE(handle);
    const auto plan = handle->plan(Operation::Install, Names{"app"});
    REQUIRE(plan);
    REQUIRE_EQ(plan->remove.size(), 1);
    CHECK_EQ(plan->remove.front().name, "old");
    CHECK_EQ(plan->add.size(), 2);
    CHECK_EQ(plan->download_size, 2048);
    REQUIRE_EQ(plan->optionals.size(), 1);
    CHECK_EQ(plan->optionals.front().name, "codec");
    CHECK_EQ(plan->optionals.front().description, "Audio");
    const auto selected = handle->plan(Operation::Install, Names{"app", "codec"});
    REQUIRE(selected);
    CHECK(selected->optionals.empty());
    CHECK_EQ(selected->add.size(), 3);
    CHECK_EQ(pi::file_utils::read_whole_file(lock.native()), "busy");
    CHECK(std::filesystem::exists(db.root.path() / "local/old-1-1/desc"));
}

TEST_CASE("preview reports blocked removals and releases failed transactions") {
    using pi::alpm::Operation;
    using Names = std::vector<std::string>;
    pi::tests::AlpmDb db;
    db.local({.name = "lib"});
    db.local({.name = "consumer", .depends = "lib"});
    db.local({.name = "old"});
    db.repo("core", {{.name = "lib"}, {.name = "new", .replaces = "old"}});
    auto handle = pi::alpm::Handle::open(db.config);
    REQUIRE(handle);
    CHECK_FALSE(handle->plan(Operation::Install, Names{"--bad"}));
    CHECK_FALSE(handle->plan(Operation::Remove, Names{}));
    const auto blocked = handle->plan(Operation::Remove, Names{"lib", "old"});
    REQUIRE_FALSE(blocked);
    CHECK_EQ(blocked.error().dependents, Names{"consumer"});
    CHECK_EQ(blocked.error().blocked, Names{"lib"});
    const auto remove = handle->plan(Operation::Remove, Names{"lib", "consumer"});
    REQUIRE(remove);
    CHECK_EQ(remove->remove.size(), 2);
    const auto current = handle->plan(Operation::Install, Names{"lib"});
    REQUIRE(current);
    CHECK(current->add.empty());
    const auto upgrade = handle->plan(Operation::Upgrade, {});
    REQUIRE(upgrade);
    REQUIRE_EQ(upgrade->remove.size(), 1);
    CHECK_EQ(upgrade->remove.front().name, "old");
    db.config.hold_pkg = {"ol*"};
    auto held          = pi::alpm::Handle::open(db.config);
    REQUIRE(held);
    CHECK_FALSE(held->plan(Operation::Remove, Names{"old"}));
    CHECK_FALSE(held->plan(Operation::Upgrade, {}));
    CHECK_FALSE(std::filesystem::exists(db.root.path() / "db.lck"));
}

TEST_CASE("a requested package skipped by --needed cannot be removed by another target") {
    using pi::alpm::Operation;
    using Names = std::vector<std::string>;
    pi::tests::AlpmDb db;
    db.local({.name = "old"});
    db.repo("core", {{.name = "old", .groups = "suite"}, {.name = "new", .conflicts = "old"}, {.name = "app", .groups = "suite"}});
    db.repo("extra", {{.name = "app", .version = "2-1", .groups = "suite"}, {.name = "tool", .groups = "suite"}});
    auto handle = pi::alpm::Handle::open(db.config);
    REQUIRE(handle);
    CHECK_FALSE(handle->plan(Operation::Install, Names{"old", "new"}));
    CHECK_FALSE(handle->plan(Operation::Install, Names{"new", "old"}));
    CHECK_FALSE(handle->plan(Operation::Install, Names{"new", "suite"}));
    auto suite = handle->plan(Operation::Install, Names{"suite", "app"});
    REQUIRE(suite);
    CHECK(suite->add.size() == 2);
    CHECK(suite->remove.empty());
    CHECK(std::ranges::all_of(suite->add, [](const auto& pkg) { return pkg.version == "1-1"; }));
    CHECK_FALSE(handle->plan(Operation::Install, Names{"unknown"}));
}

TEST_CASE("preview accepts ignored group members and selected optional dependencies like pacman --noconfirm") {
    using pi::alpm::Operation;
    using Names = std::vector<std::string>;
    pi::tests::AlpmDb db;
    db.config.ignore_pkg   = {"ignored"};
    db.config.ignore_group = {"blocked"};
    db.repo("core", {{.name = "app", .optdepends = "ignored: Audio", .groups = "suite"}, {.name = "ignored", .groups = "suite"}, {.name = "other", .groups = "blocked"}});
    auto handle = pi::alpm::Handle::open(db.config);
    REQUIRE(handle);
    const auto suite = handle->plan(Operation::Install, Names{"suite"});
    REQUIRE(suite);
    CHECK_EQ(suite->add.size(), 2);
    const auto overlap = handle->plan(Operation::Install, Names{"suite"}, Names{"ignored"});
    REQUIRE(overlap);
    CHECK(overlap->optionals.empty());
    CHECK_FALSE(handle->plan(Operation::Install, Names{"missing"}));
    const auto app = handle->plan(Operation::Install, Names{"app"});
    REQUIRE(app);
    REQUIRE_EQ(app->optionals.size(), 1);
    CHECK_EQ(app->optionals.front().name, "ignored");
    const auto chosen = handle->plan(Operation::Install, Names{"app"}, Names{"ignored"});
    REQUIRE(chosen);
    CHECK_EQ(chosen->add.size(), 2);
    CHECK(handle->plan(Operation::Install, Names{"other"}));
}

TEST_CASE("installations and removals are planned as one change") {
    using Names = std::vector<std::string>;
    pi::tests::AlpmDb db;
    db.local({.name = "viewer", .depends = "codec\nfonts"});
    db.local({.name = "codec", .depends = "tables", .dependency = true});
    db.local({.name = "tables", .dependency = true});
    db.local({.name = "fonts", .dependency = true});
    db.local({.name = "sound"});
    db.local({.name = "sound-bluetooth", .depends = "sound"});
    db.local({.name = "lib"});
    db.local({.name = "consumer", .depends = "lib"});
    db.repo("core", {
                        {.name = "app"},
                        {.name = "player", .depends = "codec"},
                        {.name = "plugin", .depends = "viewer"},
                        {.name = "newsound", .conflicts = "sound"},
                        {.name = "rival", .conflicts = "viewer"},
                    });
    auto handle = pi::alpm::Handle::open(db.config);
    REQUIRE(handle);
    const auto names = [](const auto& packages) {
        Names result;
        for (const auto& pkg : packages) {
            result.push_back(pkg.name);
        }
        std::ranges::sort(result);
        return result;
    };

    const auto plain = handle->plan_changes(Names{"app"}, Names{"viewer"});
    REQUIRE(plain);
    CHECK_EQ(names(plain->add), Names{"app"});
    CHECK_EQ(names(plain->remove), Names{"codec", "fonts", "tables", "viewer"});
    CHECK_EQ(std::ranges::count_if(plain->remove, &pi::alpm::Plan::Package::requested), 1);
    CHECK_EQ(plain->removals, Names{"viewer"});
    CHECK(plain->replaced.empty());
    CHECK_FALSE(plain->remove_first);

    // what the new package needs stays, along with what that needs
    const auto shared = handle->plan_changes(Names{"player"}, Names{"viewer"});
    REQUIRE(shared);
    CHECK_EQ(names(shared->remove), Names{"fonts", "viewer"});

    // the installation already takes the removed package away
    const auto rival = handle->plan_changes(Names{"rival"}, Names{"viewer"});
    REQUIRE(rival);
    CHECK_EQ(rival->replaced, Names{"viewer"});
    CHECK(rival->removals.empty());
    CHECK_FALSE(rival->remove_first);

    // sound-bluetooth is in the way of the replacement until it is gone
    const auto sound = handle->plan_changes(Names{"newsound"}, Names{"sound", "sound-bluetooth"});
    REQUIRE(sound);
    CHECK(sound->remove_first);
    CHECK(sound->replaced.empty());
    CHECK_EQ(names(sound->remove), Names{"sound", "sound-bluetooth"});

    const auto needed = handle->plan_changes(Names{"plugin"}, Names{"viewer"});
    REQUIRE_FALSE(needed);
    CHECK(needed.error().error.context.contains("plugin requires viewer"));
    const auto blocked = handle->plan_changes(Names{"app"}, Names{"lib"});
    REQUIRE_FALSE(blocked);
    CHECK_EQ(blocked.error().dependents, Names{"consumer"});
    CHECK_FALSE(handle->plan_changes(Names{"app"}, Names{}));
    CHECK_FALSE(handle->plan_changes(Names{"app"}, Names{"app"}));
    CHECK_FALSE(handle->plan_changes(Names{"app"}, Names{"missing"}));

    db.config.hold_pkg = {"font*"};
    auto held          = pi::alpm::Handle::open(db.config);
    REQUIRE(held);
    CHECK_FALSE(held->plan_changes(Names{"app"}, Names{"viewer"}));
    CHECK_FALSE(std::filesystem::exists(db.root.path() / "db.lck"));
}

TEST_CASE("an upgrade leaves out what it is told to") {
    using pi::alpm::Operation;
    using Names = std::vector<std::string>;
    pi::tests::AlpmDb db;
    db.config.ignore_pkg = {"pinned"};
    for (const auto* name : {"app", "lib", "tool", "pinned"}) {
        db.local({.name = name});
    }
    db.repo("core", {{.name = "app", .version = "2-1", .depends = "lib>=2"}, {.name = "lib", .version = "2-1"}, {.name = "tool", .version = "2-1"}, {.name = "pinned", .version = "2-1"}});
    auto handle = pi::alpm::Handle::open(db.config);
    REQUIRE(handle);
    const auto upgraded = [&](const Names& skipped) {
        const auto plan = handle->plan(Operation::Upgrade, skipped);
        REQUIRE(plan);
        Names names;
        for (const auto& pkg : plan->add) {
            names.push_back(pkg.name);
        }
        std::ranges::sort(names);
        return names;
    };
    CHECK_EQ(upgraded({}), Names{"app", "lib", "tool"});
    CHECK_EQ(upgraded({"tool", "pinned"}), Names{"app", "lib"});
    CHECK_EQ(upgraded({"app", "lib"}), Names{"tool"});
    // another update needs the one that is left out
    const auto broken = handle->plan(Operation::Upgrade, Names{"lib"});
    REQUIRE_FALSE(broken);
    CHECK(broken.error().error.context.contains("app requires lib>=2"));
    // nothing sticks to the handle
    CHECK_EQ(upgraded({}), Names{"app", "lib", "tool"});
}
